#!/usr/bin/env python3
"""C43 (22 Nov): overnight runs on the densest networks of the MaxSAT Lib's mpe family, WMaxCDCL against WMaxACDC.

    python3 -I tools/analysis/c43_mpe_overnight.py list  BATCH
    python3 -I tools/analysis/c43_mpe_overnight.py run   BATCH [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c43_mpe_overnight.py report BATCH

Batches (each with its own rows, results/c43_mpe_<batch>.csv, and outputs, results/raw/c43_mpe_<batch>/out/<config>/):
  hour   the user, 22 Nov: "Let us run random-net-50-5_network-8 for an hour". The one dense instance of the 2023
         exact weighted track that WMaxCDCL did not solve within that evaluation's hour (another solver needed
         2,356 s), and that no configuration solved within 20 minutes on any of seeds 1 to 4
         (tools/analysis/c43_mpe_seeds.py). Seeds 1 to 3, 3,600 s of CPU. The question: does either solver
         solve it within the hour, and does WMaxACDC solve it where WMaxCDCL does not (the goal: more instances
         solved within the hour)?
  dense  the other 29 networks of the family's three densest classes, random-net-50-5 (nodes, parents), -40-5 and
         -30-6, ten networks each; none was solved within the encoder check's 3 s. Seed 1, 1,200 s. The
         question: over the family's hardest class, how often does one solver solve within 20 minutes what the
         other does not, and what is the time ratio where both solve (0.67 over seeds 1 to 4 on the 2023 track's
         dense instances)?
Configurations of the frozen WMaxACDC built with C43 (d70f77838fde), 6 at a time:
  wmaxcdcl   without switches, which searches as WMaxCDCL 2026 (C41, step 1)
  wmaxacdc   MaxACDC's default switches, with the fixed orientation (every value variable gets its at-most-one
             clause on these networks)
Recorded per run: the outcome, CPU time, conflicts, decisions, propagations, instructions, peak memory, the times of
better solutions (o_trace) and of the lower bound's steps (lb_trace), and the encoder's summary. The files are
unpacked next to their .gz copies (the model check reads text).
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
BINARY = (D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc", "d70f77838fde")
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"wmaxcdcl": [], "wmaxacdc": DEFAULT}
FOLDER = "data/mse/mpe/maxsat_instances/master_set/weighted/mpe"
HARD = "random-net-50-5_network-8"
BATCHES = {
    "hour": dict(instances=[HARD], seeds=[1, 2, 3], limit=3600),
    "dense": dict(instances=[f"random-net-{c}_network-{k}" for c in ("50-5", "40-5", "30-6") for k in range(1, 11)
                             if f"random-net-{c}_network-{k}" != HARD], seeds=[1], limit=1200),
}
FIELDS = D.FIELDS + ["file", "lb_trace", "enc"]


def file_of(name):
    return f"{FOLDER}/{name}.net.wcnf"


def paths(batch):
    return RES / f"c43_mpe_{batch}.csv", RES / "raw" / f"c43_mpe_{batch}"


def load(batch):
    out_csv, _ = paths(batch)
    runs = {}
    if out_csv.exists():
        for r in csv.DictReader(open(out_csv)):
            runs[(r["config"], r["instance"], int(r["seed"]))] = r
    return runs


def jobs(batch, runs):
    b = BATCHES[batch]
    return [(cfg, s, seed) for s in b["instances"] for seed in b["seeds"] for cfg in CONFIGS
            if (cfg, s, seed) not in runs]


def do_list(a):
    b = BATCHES[a.batch]
    print(f"{a.batch}: {len(b['instances'])} instances x {len(b['seeds'])} seeds x {len(CONFIGS)} configurations, "
          f"{b['limit']} s; {len(jobs(a.batch, load(a.batch)))} runs to do")
    return 0


def do_run(a):
    b = BATCHES[a.batch]
    out_csv, raw = paths(a.batch)
    (raw / "out").mkdir(parents=True, exist_ok=True)
    dst = raw / "wmaxacdc"
    if not dst.exists():
        shutil.copy2(BINARY[0], dst)
    if D.sha(dst) != BINARY[1]:
        sys.exit(f"{dst} is {D.sha(dst)}, not {BINARY[1]}")
    files = {file_of(s): D.sha(D.REPO / file_of(s)) for s in b["instances"]}
    D.check_label(raw, dict(binary=BINARY[1], limit=b["limit"], seeds=b["seeds"], configs=CONFIGS, files=files))
    todo = jobs(a.batch, load(a.batch))
    print(f"{len(todo)} runs, up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, s, seed = j
        sub = raw / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(dst, file_of(s), CONFIGS[cfg], seed, b["limit"], sub)
        row.update(group=f"c43_mpe_{a.batch}", family="mpe", instance=s, config=cfg, seed=seed, limit=b["limit"],
                   binary_sha=BINARY[1], commit=cm, file=file_of(s))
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
                D.append(out_csv, [row], FIELDS)
                print(f"  {k}/{len(todo)} {row['config']:8s} {row['instance']:28s} seed {row['seed']} {row['status']:8s} "
                      f"{float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, lb {row['lb'] or '-'}, "
                      f"conflicts {row['conflicts']}, {time.time() - t0:.0f} s in all", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def do_report(a):
    b = BATCHES[a.batch]
    runs = load(a.batch)
    print("| instance | seed | WMaxCDCL: status, CPU s, best, lb | WMaxACDC: status, CPU s, best, lb | CPU ratio |")
    print("|---|---:|---|---|---:|")
    ratios, only = [], {"wmaxcdcl": 0, "wmaxacdc": 0}
    for s in b["instances"]:
        for seed in b["seeds"]:
            x, y = runs.get(("wmaxcdcl", s, seed)), runs.get(("wmaxacdc", s, seed))
            if not (x and y):
                continue
            cell = lambda r: f"{r['status']}, {float(r['user']):.0f}, {r['best'] or '-'}, {r['lb'] or '-'}"  # noqa: E731
            q = ""
            if x["status"] == "ok" and y["status"] == "ok":
                ratios.append(float(y["user"]) / float(x["user"]))
                q = f"{ratios[-1]:.2f}"
                if x["best"] != y["best"]:
                    q += " OPTIMA DIFFER"
            elif x["status"] == "ok" or y["status"] == "ok":
                only["wmaxcdcl" if x["status"] == "ok" else "wmaxacdc"] += 1
            print(f"| {s} | {seed} | {cell(x)} | {cell(y)} | {q} |")
    print(f"\nboth solve: {len(ratios)} pairs, CPU ratio {gmean(ratios):.2f}"
          + (f" ({min(ratios):.2f} to {max(ratios):.2f})" if ratios else "")
          + f"; only WMaxCDCL solves {only['wmaxcdcl']}, only WMaxACDC solves {only['wmaxacdc']}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    for name in ("list", "run", "report"):
        p = sub.add_parser(name)
        p.add_argument("batch", choices=list(BATCHES))
        if name == "run":
            p.add_argument("--jobs", type=int, default=6)
            p.add_argument("--max-load", type=float, default=4.0)
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
