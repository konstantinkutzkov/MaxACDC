#!/usr/bin/env python3
"""C35 (21 Nov): the mpe trial, WMaxCDCL against WMaxACDC on six instances that WMaxCDCL needs minutes for, with the
encoding of the weighted constraints recorded.

    python3 -I tools/analysis/c35_mpe_trial.py dump         # each instance's constraints, from WMaxACDC's encoder
    python3 -I tools/analysis/c35_mpe_trial.py encoding     # how much of each weighted constraint is written
    python3 -I tools/analysis/c35_mpe_trial.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c35_mpe_trial.py report

The user, 21 Nov: "Yes, run the mpe trial. But we should analyze if our encoding of weighted constraints is good
enough, so record such data too".

The question: on instances that WMaxCDCL needs minutes for, do the constraints shorten the search (time and conflicts
to the optimum and to its proof)? The instances: six of the MaxSAT Lib's family mpe (random Bayesian networks, weighted;
data/mse/mpe/, fetched on 21 Nov) that the plain WMaxCDCL solved in 88 to 528 s in the exact weighted track of the
MaxSAT Evaluation 2023 (its published results, the benchmark set of the WMaxCDCL paper); the encoder check
(tools/analysis/c35_enccheck.py) writes constraints on all six, counting ones on three of them.

run: two configurations of the frozen WMaxACDC of C41, step 3 (9a79b40c012e), seed 1, 1,200 s of CPU, 6 at a time:
  wmaxcdcl   without switches, which searches as WMaxCDCL 2026 (C41, step 1)
  wmaxacdc   MaxACDC's default switches
Recorded per run (results/c35_mpe_trial.csv; outputs in results/raw/c35_mpe_trial/out/<config>/, not committed): the
outcome, CPU time, conflicts, decisions, propagations, instructions, peak memory, the time of each better solution
(o_trace) and of each step of the lower bound (lb_trace), and the encoder's summary.

dump and encoding, the encoding's record: WMaxACDC with its default switches and -acdc-encode-dump for 5 s on each
instance prints the formula its encoder sees (after the preprocessing and the hardening of BMO layers), every
variable's constraint and the form and kept terms of each one it writes. tools/acdcw.py rebuilds the constraints with
their weights on that formula (C41, step 2: the same constraints as WMaxACDC's). Per constraint (results/
c35_mpe_encoding.csv): its kind, terms, bound, total weight, escapes and delay (the fewest heaviest terms whose weight
passes the bound, plus the escapes); whether it is written, and if so its form and kept terms, the weight share of the
kept terms, the delay of what is written (none if the kept terms cannot pass the bound) and its strength. The strength,
as in tools/analysis/c41_classes.py: among random assignments of the terms (each true with probability 1/2) that
violate the weighted constraint, the share the written clauses also forbid; over all of them and over the near misses,
whose weight passes the bound by at most 2% of the total weight. A constraint that is not written was left out by the
delay gate (its delay above 5, with hard clauses in the formula) or by the budget.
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

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import acdcw as A  # noqa: E402
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c41_encoder_check as E  # noqa: E402

RES = D.RES
LABEL = "c35_mpe_trial"
OUT_CSV = RES / f"{LABEL}.csv"
ENC_CSV = RES / "c35_mpe_encoding.csv"
RAW = RES / "raw" / LABEL
LIMIT, SEED, DUMP_LIMIT = 1200, 1, 5
SAMPLES, NEAR = 4000, 0.02
BINARY = (RES / "raw" / "c41_screen" / "wmaxacdc", "9a79b40c012e")
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"wmaxcdcl": [], "wmaxacdc": DEFAULT}
FOLDER = "data/mse/mpe/maxsat_instances/master_set/weighted/mpe"
MSE23 = {  # instance -> the plain WMaxCDCL's CPU time in the exact weighted track of the MaxSAT Evaluation 2023
    "random-net-30-4_network-9": 88.0, "random-net-180-1_network-3": 90.3, "random-net-220-1_network-4": 133.1,
    "random-net-100-2_network-4": 275.7, "random-net-50-4_network-2": 472.4, "random-net-300-1_network-8": 528.4,
}
FIELDS = D.FIELDS + ["file", "mse23", "lb_trace", "enc"]
ENC_FIELDS = ["instance", "var", "strict", "kind", "terms", "bound", "total", "esc", "delay", "written", "form", "keep",
              "kept_share", "delay_written", "strength", "strength_near", "near_n"]


def file_of(name):
    return f"{FOLDER}/{name}.net.wcnf"


def frozen():
    dst = RAW / "wmaxacdc"
    dst.parent.mkdir(parents=True, exist_ok=True)
    if not dst.exists():
        shutil.copy2(BINARY[0], dst)
    if D.sha(dst) != BINARY[1]:
        sys.exit(f"{dst} is {D.sha(dst)}, not {BINARY[1]}")
    return dst


# --- the encoding ------------------------------------------------------------------------------------------------
def do_dump(a):
    b = frozen()
    (RAW / "dump").mkdir(parents=True, exist_ok=True)
    for name in MSE23:
        out = subprocess.run([str(b)] + DEFAULT + ["-acdc-encode-dump", f"-rnd-seed={SEED}", f"-cpu-lim={DUMP_LIMIT}",
                                                   str(D.REPO / file_of(name))],
                             capture_output=True, text=True, timeout=10 * DUMP_LIMIT + 60).stdout
        (RAW / "dump" / f"{name}.txt").write_text(out)
        print(f"{name}: {len(out.splitlines())} lines", flush=True)
    return 0


def strength(ws, bound, keep, rng):
    """Among random term assignments (each term true with probability 1/2) that violate the constraint, the share the
    written clauses forbid: the plain form over the keep heaviest terms forbids exactly the assignments whose true kept
    terms weigh more than the bound. Over all violating assignments and over the near misses."""
    w = np.array(ws, dtype=float)
    x = rng.random((SAMPLES, len(w))) < 0.5
    full = x @ w
    kept = x[:, :keep] @ w[:keep]
    bad = full > bound
    near = bad & (full <= bound + NEAR * w.sum())
    caught = kept > bound
    s = float((caught & bad).sum() / bad.sum()) if bad.any() else math.nan
    sn = float((caught & near).sum() / near.sum()) if near.any() else math.nan
    return s, sn, int(near.sum())


def do_encoding(a):
    rng = np.random.default_rng(SEED)
    rows = []
    for name in MSE23:
        d = E.parse_dump((RAW / "dump" / f"{name}.txt").read_text())
        an, _ = E.analysis(d)
        for c in an.cons:
            if c.kind not in ("counting", "one_clause"):
                continue
            ws = c.weights()
            kept = d["kept"].get((c.var, c.strict))  # (form, keep, terms) of a written constraint
            row = dict(instance=name, var=c.var, strict=int(c.strict), kind=c.kind, terms=len(ws), bound=c.bound,
                       total=sum(ws), esc=len(c.esc), delay=A.delay_of(c, False), written=int(kept is not None),
                       form="", keep="", kept_share="", delay_written="", strength="", strength_near="", near_n="")
            if kept is not None and c.kind == "counting":
                form, keep, nt = kept
                if nt != len(ws):
                    sys.exit(f"{name}: var {c.var} has {len(ws)} terms here, {nt} in the dump")
                acc, dw = 0, math.inf
                for k, w in enumerate(ws[:keep], 1):
                    acc += w
                    if acc > c.bound:
                        dw = k + len(c.esc)
                        break
                s, sn, nn = strength(ws, c.bound, keep, rng)
                row.update(form=form, keep=keep, kept_share=round(sum(ws[:keep]) / sum(ws), 4), delay_written=dw,
                           strength=round(s, 4), strength_near=round(sn, 4), near_n=nn)
            elif kept is not None:
                row.update(form="one", keep=0, delay_written=row["delay"], strength=1.0, strength_near=1.0)
            rows.append(row)
    with open(ENC_CSV, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=ENC_FIELDS)
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} constraints, rows in {ENC_CSV.relative_to(D.SOLVER)}")
    print_encoding(rows)
    return 0


def med(xs):
    xs = [x for x in xs if x == x and x != math.inf]
    return f"{st.median(xs):.2f}" if xs else "-"


def print_encoding(rows):
    print("\n| instance | kind | built | written | delay built / written (median) | written exactly / cut | "
          "cut: kept weight share | cut: cannot act | cut: strength all / near misses |")
    print("|---|---|---:|---:|---|---|---:|---:|---|")
    for name in MSE23:
        for kind in ("counting", "one_clause"):
            rs = [r for r in rows if r["instance"] == name and r["kind"] == kind]
            if not rs:
                continue
            wr = [r for r in rs if r["written"]]
            cut = [r for r in wr if kind == "counting" and r["keep"] != "" and r["keep"] < r["terms"]]
            exact = len(wr) - len(cut) if kind == "counting" else len(wr)
            never = sum(1 for r in cut if r["delay_written"] == math.inf)
            print(f"| {name} | {kind} | {len(rs)} | {len(wr)} | {med([float(r['delay']) for r in rs])} / "
                  f"{med([float(r['delay_written']) for r in wr])} | {exact} / {len(cut)} | "
                  f"{med([r['kept_share'] for r in cut])} | {never} | "
                  f"{med([r['strength'] for r in cut])} / {med([r['strength_near'] for r in cut])} |")


# --- the runs ----------------------------------------------------------------------------------------------------
def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["config"], r["instance"])] = r
    return runs


def jobs(runs):
    order = sorted(MSE23, key=lambda s: -MSE23[s])  # the longest first
    return [(cfg, s) for s in order for cfg in CONFIGS if (cfg, s) not in runs]


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    b = frozen()
    files = {file_of(s): D.sha(D.REPO / file_of(s)) for s in MSE23}
    D.check_label(RAW, dict(binary=BINARY[1], limit=LIMIT, seed=SEED, configs=CONFIGS, files=files))
    todo = jobs(load())
    print(f"{len(todo)} runs, up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, s = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(b, file_of(s), CONFIGS[cfg], SEED, LIMIT, sub)
        row.update(group=LABEL, family="mpe", instance=s, config=cfg, seed=SEED, limit=LIMIT, binary_sha=BINARY[1],
                   commit=cm, file=file_of(s), mse23=MSE23[s])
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
                print(f"  {k}/{len(todo)} {row['config']:8s} {row['instance']:28s} {row['status']:8s} "
                      f"{float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, conflicts {row['conflicts']}, "
                      f"{time.time() - t0:.0f} s in all", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def first_time(trace, value):
    """The time of the first entry of an o_trace or lb_trace ("seconds:value ...") equal to value."""
    for item in (trace or "").split():
        t, v = item.split(":")
        if v == str(value):
            return float(t)
    return None


def do_report(a):
    runs = load()
    print("| instance | MSE 2023 | WMaxCDCL: status, CPU s, conflicts | WMaxACDC: status, CPU s, conflicts | "
          "CPU ratio | conflict ratio | optimum (both) | optimum first found at: WMaxCDCL / WMaxACDC |")
    print("|---|---:|---|---|---:|---:|---|---|")
    for s in sorted(MSE23, key=lambda s: MSE23[s]):
        x, y = runs.get(("wmaxcdcl", s)), runs.get(("wmaxacdc", s))
        if not (x and y):
            continue
        cell = lambda r: f"{r['status']}, {float(r['user']):.1f}, {int(r['conflicts'] or 0):,}"  # noqa: E731
        both = x["status"] == "ok" and y["status"] == "ok"
        cr = f"{float(y['user']) / float(x['user']):.2f}" if both else "-"
        kr = f"{int(y['conflicts']) / max(1, int(x['conflicts'])):.2f}" if both else "-"
        opt = (x["best"] if x["best"] == y["best"] else f"{x['best']} / {y['best']} DIFFER") if both else "-"
        f1, f2 = first_time(x["o_trace"], x["best"]), first_time(y["o_trace"], y["best"])
        fmt = lambda t: "-" if t is None else f"{t:.1f} s"  # noqa: E731
        print(f"| {s} | {MSE23[s]:.0f} s | {cell(x)} | {cell(y)} | {cr} | {kr} | {opt} | {fmt(f1)} / {fmt(f2)} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("dump")
    sub.add_parser("encoding")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"dump": do_dump, "encoding": do_encoding, "run": do_run, "report": do_report}.get(
        a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
