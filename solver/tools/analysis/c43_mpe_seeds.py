#!/usr/bin/env python3
"""C43 (21 Nov): the mpe instances again with the orientation fixed, seeds 1 to 4.

    python3 -I tools/analysis/c43_mpe_seeds.py dump          # the new encodings of the dense instances
    python3 -I tools/analysis/c43_mpe_seeds.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c43_mpe_seeds.py report

The user, 21 Nov: "Yes, rerun the three dense mpe instances and maybe a few more, and you can also use a few seeds as
I will leave the laptop for something like 2 hours".

The question: with every value variable given its at-most-one clause (C43: the orientation counts every soft clause),
does WMaxACDC's gain over WMaxCDCL on dense networks (two or more parents per node) grow toward that on networks with
one parent per node, and does the gain hold over seeds? Before the fix, the dense instances had 43 to 58% of their
at-most-one pairs written and gained 0.73 to 0.84 (one seed), the one-parent ones had all and gained 0.56 to 0.73
(tools/analysis/c35_mpe_trial.py, notes/results.md).

The instances, eight of the MaxSAT Lib's mpe family in the exact weighted track of the MaxSAT Evaluation 2023, with
the plain WMaxCDCL's time there (an hour's limit, a slower machine):
  dense       random-net-30-4_network-9 (88 s), -100-2_network-4 (276 s), -50-4_network-2 (472 s): the trial's three;
              random-net-30-5_network-10 (21.5 s), -50-5_network-8 (not solved in the hour; another solver 2,356 s);
  one parent  random-net-180-1_network-3 (90 s), -220-1_network-4 (133 s), -300-1_network-8 (528 s): the trial's three,
              whose constraints the fix leaves as they were.
Configurations of one frozen WMaxACDC built with C43 (d70f77838fde), 1,200 s of CPU, seeds 1 to 4, 6 at a time:
  wmaxcdcl        without switches, which searches as WMaxCDCL 2026 (C41, step 1)
  wmaxacdc        MaxACDC's default switches, with the fixed orientation
  wmaxacdc-short  the same with -acdc-orient-short, the orientation before the fix (dense instances only; on the
                  one-parent ones it writes the same constraints)
With seed 1, wmaxcdcl and wmaxacdc-short repeat the trial's two configurations (the binary 9a79b40c012e), so their
conflicts there must be the trial's. Recorded per run (results/c43_mpe_seeds.csv; outputs in
results/raw/c43_mpe_seeds/out/<config>/, not committed): the outcome, CPU time, conflicts, decisions, propagations,
instructions, peak memory, the times of better solutions (o_trace) and of the lower bound's steps (lb_trace), the
encoder's summary.

dump: the encoder dump of each dense instance with the fixed orientation (5 s): the variables with a one-clause
constraint, the at-most-one pairs written (of all pairs of the at-least-one clauses), the counting constraints written.
"""
import argparse
import csv
import math
import shutil
import statistics as st
import subprocess
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c41_encoder_check as E  # noqa: E402

RES = D.RES
LABEL = "c43_mpe_seeds"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
LIMIT, SEEDS, DUMP_LIMIT = 1200, (1, 2, 3, 4), 5
BINARY = (D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc", "d70f77838fde")
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"wmaxcdcl": [], "wmaxacdc": DEFAULT, "wmaxacdc-short": DEFAULT + ["-acdc-orient-short"]}
FOLDER = "data/mse/mpe/maxsat_instances/master_set/weighted/mpe"
INSTANCES = {  # instance -> (group, the plain WMaxCDCL's CPU time in the MaxSAT Evaluation 2023; 3600: not solved)
    "random-net-30-4_network-9": ("dense", 88.0), "random-net-100-2_network-4": ("dense", 275.7),
    "random-net-50-4_network-2": ("dense", 472.4), "random-net-30-5_network-10": ("dense", 21.5),
    "random-net-50-5_network-8": ("dense", 3600.0),
    "random-net-180-1_network-3": ("one parent", 90.3), "random-net-220-1_network-4": ("one parent", 133.1),
    "random-net-300-1_network-8": ("one parent", 528.4),
}
FIELDS = D.FIELDS + ["file", "mse23", "lb_trace", "enc"]


def file_of(name):
    return f"{FOLDER}/{name}.net.wcnf"


def configs_of(name):
    return [c for c in CONFIGS if c != "wmaxacdc-short" or INSTANCES[name][0] == "dense"]


def frozen():
    dst = RAW / "wmaxacdc"
    dst.parent.mkdir(parents=True, exist_ok=True)
    if not dst.exists():
        shutil.copy2(BINARY[0], dst)
    if D.sha(dst) != BINARY[1]:
        sys.exit(f"{dst} is {D.sha(dst)}, not {BINARY[1]}")
    return dst


def do_dump(a):
    b = frozen()
    (RAW / "dump").mkdir(parents=True, exist_ok=True)
    print("| instance | variables | one-clause constraints | at-most-one pairs written | counting constraints written | clauses |")
    print("|---|---:|---:|---|---:|---:|")
    for name, (group, _) in INSTANCES.items():
        if group != "dense":
            continue
        out = subprocess.run([str(b)] + DEFAULT + ["-acdc-encode-dump", f"-cpu-lim={DUMP_LIMIT}", str(D.REPO / file_of(name))],
                             capture_output=True, text=True, timeout=10 * DUMP_LIMIT + 60).stdout
        (RAW / "dump" / f"{name}.txt").write_text(out)
        d = E.parse_dump(out)
        if d["vars"] is None:
            print(f"| {name} | no dump within {DUMP_LIMIT} s | | | | |")
            continue
        one = {v for (v, strict), (form, _, _) in d["kept"].items() if form == "one"}
        counting = sum(1 for (form, _, _) in d["kept"].values() if form != "one")
        tot = cov = 0
        for h in d["hard"]:
            vs = [abs(x) for x in h]
            for i in range(len(vs)):
                for j in range(i + 1, len(vs)):
                    tot += 1
                    cov += vs[i] in one or vs[j] in one
        print(f"| {name} | {d['vars']} | {len(one)} | {cov} of {tot} | {counting} | {d['stats'].get('clauses')} |")
    return 0


def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["config"], r["instance"], int(r["seed"]))] = r
    return runs


def jobs(runs):
    order = sorted(INSTANCES, key=lambda s: -INSTANCES[s][1])  # the longest first
    return [(cfg, s, seed) for s in order for seed in SEEDS for cfg in configs_of(s) if (cfg, s, seed) not in runs]


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    b = frozen()
    files = {file_of(s): D.sha(D.REPO / file_of(s)) for s in INSTANCES}
    D.check_label(RAW, dict(binary=BINARY[1], limit=LIMIT, seeds=list(SEEDS), configs=CONFIGS, files=files))
    todo = jobs(load())
    print(f"{len(todo)} runs, up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, s, seed = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(b, file_of(s), CONFIGS[cfg], seed, LIMIT, sub)
        row.update(group=LABEL, family=INSTANCES[s][0], instance=s, config=cfg, seed=seed, limit=LIMIT,
                   binary_sha=BINARY[1], commit=cm, file=file_of(s), mse23=INSTANCES[s][1])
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
                print(f"  {k}/{len(todo)} {row['config']:14s} {row['instance']:28s} seed {row['seed']} {row['status']:8s} "
                      f"{float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, conflicts {row['conflicts']}, "
                      f"{time.time() - t0:.0f} s in all", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def do_report(a):
    runs = load()
    trial = {(r["config"], r["instance"]): r for r in csv.DictReader(open(RES / "c35_mpe_trial.csv"))}
    print("| instance | group | config | solved | CPU s by seed | ratio to WMaxCDCL by seed (both solved) | geometric mean |")
    print("|---|---|---|---:|---|---|---:|")
    for s, (group, _) in INSTANCES.items():
        for cfg in configs_of(s):
            rows = [runs.get((cfg, s, seed)) for seed in SEEDS]
            if not any(rows):
                continue
            cpu = ["-" if not r else (f"{float(r['user']):.0f}" if r["status"] == "ok" else "-") for r in rows]
            ratios = []
            for seed, r in zip(SEEDS, rows):
                x = runs.get(("wmaxcdcl", s, seed))
                if cfg != "wmaxcdcl" and r and x and r["status"] == "ok" and x["status"] == "ok":
                    ratios.append(float(r["user"]) / float(x["user"]))
            solved = sum(1 for r in rows if r and r["status"] == "ok")
            print(f"| {s} | {group} | {cfg} | {solved}/{sum(1 for r in rows if r)} | {' / '.join(cpu)} | "
                  f"{' / '.join(f'{q:.2f}' for q in ratios) or '-'} | {gmean(ratios):.2f} |")
    print("\nper group, the geometric mean of the CPU ratio to WMaxCDCL over instances and seeds where both solve:")
    for group in ("dense", "one parent"):
        for cfg in ("wmaxacdc", "wmaxacdc-short"):
            qs = []
            for s, (g, _) in INSTANCES.items():
                if g != group or cfg not in configs_of(s):
                    continue
                for seed in SEEDS:
                    r, x = runs.get((cfg, s, seed)), runs.get(("wmaxcdcl", s, seed))
                    if r and x and r["status"] == "ok" and x["status"] == "ok":
                        qs.append(float(r["user"]) / float(x["user"]))
            if qs:
                print(f"  {group:10s} {cfg:14s} {gmean(qs):.2f} over {len(qs)} pairs (range {min(qs):.2f} to {max(qs):.2f})")
    bad = [k for k, r in runs.items() if r["status"] == "ok" and any(
        x["status"] == "ok" and x["best"] != r["best"] for kk, x in runs.items() if kk[1:] == k[1:])]
    print(f"\noptima that differ between configurations: {len(bad)}")
    same = []
    for s in INSTANCES:
        for cfg, old in (("wmaxcdcl", "wmaxcdcl"), ("wmaxacdc-short", "wmaxacdc")):
            r, t = runs.get((cfg, s, 1)), trial.get((old, s))
            if r and t:
                same.append((s, cfg, r["conflicts"] == t["conflicts"], r["conflicts"], t["conflicts"]))
    if same:
        print(f"seed 1 against the trial (binary 9a79b40c012e), the same conflicts: {sum(x[2] for x in same)} of {len(same)}")
        for x in same:
            if not x[2]:
                print(f"  {x[0]} {x[1]}: {x[3]} here, {x[4]} in the trial")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("dump")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"dump": do_dump, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
