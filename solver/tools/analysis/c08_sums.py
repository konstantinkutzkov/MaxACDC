#!/usr/bin/env python3
"""C08, step 1: how much could sums of constraints prune? (solver/PLAN.md, C08, step 1)

    python3 tools/analysis/c08_sums.py run [--seeds 3] [--jobs 4]   # the solver with -acdc-nodes and -acdc-dump
    python3 tools/analysis/c08_sums.py analyze [--jobs 6]           # the LPs; one row per run in results/c08_sums.csv
    python3 tools/analysis/c08_sums.py report

At each decision node of a run (written by -acdc-nodes, before the decision), the active constraints are those whose l_v is
false; each acts over its open terms, with its bound reduced by the weight of its true terms. The LP of the active constraints
over [0, 1] is infeasible exactly when some nonnegative weighted sum of them has a negative bound after cancellation (Farkas):
then a sum prunes the node, although no single constraint does (our check prunes those). For such a node a deletion filter
gives a minimal infeasible subset; the pair test (unit weights: the complementary open terms of two constraints, each pair
counted with the smaller weight, outweigh their two reduced bounds) is tried first.

The share of the search below such nodes: the conflicts from a prunable node until the search backtracks below its level
(for a node at level 0, until the bound changes), counted from the topmost prunable nodes only.
"""
import argparse
import csv
import math
import os
import re
import statistics as st
import subprocess
import sys
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path

import numpy as np
from scipy.optimize import linprog

SOLVER = Path(__file__).resolve().parents[2]
REPO = SOLVER.parent
BINARY = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"
RAW = SOLVER / "results" / "raw" / "c08_nodes"
CSV = SOLVER / "results" / "c08_sums.csv"
sys.path.insert(0, str(Path(__file__).resolve().parent))
import c13_grid as g  # noqa: E402  (the panel's paths)

INSTANCES = {i: g.INSTANCES[i] for i in ("gnp-d16_s9", "pm1s_80.1", "p2500", "maxcut-reg4_s4")}
SWITCHES = ["-acdc-fixed", "-acdc-rename-map", "-acdc-dump"]


# --------------------------------------------------------------------------------------------------------------- runs
def search_key(out):
    k = [re.search(r"^c %s\s*:\s*(\d+)" % n, out, re.M) for n in ("conflicts", "decisions", "propagations")]
    return [m.group(1) if m else None for m in k] + re.findall(r"^o \d+", out, re.M)[-1:]


def one_run(job):
    inst, seed = job
    RAW.mkdir(parents=True, exist_ok=True)
    path = str(REPO / INSTANCES[inst])
    base = [str(BINARY), f"-rnd-seed={seed}"] + SWITCHES
    nodes = RAW / f"{inst}_s{seed}.nodes"
    on = subprocess.run(base + [f"-acdc-nodes={nodes}", path], capture_output=True, text=True)
    off = subprocess.run(base + [path], capture_output=True, text=True)
    (RAW / f"{inst}_s{seed}.out").write_text(on.stdout)
    same = search_key(on.stdout) == search_key(off.stdout) and on.returncode == off.returncode == 30
    return inst, seed, on.returncode, same


def do_run(a):
    jobs = [(i, s) for i in INSTANCES for s in range(1, a.seeds + 1)]
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        res = list(ex.map(one_run, jobs))
    bad = [r for r in res if r[2] != 30 or not r[3]]
    for r in res:
        print(f"  {r[0]} seed {r[1]}: exit {r[2]}, search {'identical' if r[3] else 'DIFFERENT'} without the node file")
    print(f"{len(res)} runs, {len(bad)} not solved or not identical")
    return 1 if bad else 0


# ----------------------------------------------------------------------------------------------------------- reading
def read_constraints(out_path):
    cons = []
    for line in open(out_path):
        if line.startswith("c acdc-dump var ") and " constraint pref " in line:
            m = re.match(r"c acdc-dump var (\d+) constraint pref (-?\d+) bound (-?\d+) terms (.*) 0\s*$", line)
            terms = [(int(x.split(":")[0]), int(x.split(":")[1])) for x in m.group(4).split()]
            cons.append((int(m.group(2)), int(m.group(3)), terms))
    total = re.findall(r"^c conflicts\s*:\s*(\d+)", open(out_path).read(), re.M)
    return cons, int(total[-1]) if total else None


def read_nodes(path):
    nodes = []
    for line in open(path):
        if line.startswith("N "):
            t = line.split()
            nodes.append((int(t[1]), int(t[2]), int(t[3]), set(int(x) for x in t[4:-1])))
    return nodes


# ---------------------------------------------------------------------------------------------------------- the LPs
def active_rows(cons, true):
    """The active constraints at a node: (reduced bound, open terms), without those no assignment of the open terms can
    violate (implied by the box [0, 1], so they never change the LP's feasibility). Also the number already violated."""
    rows, violated = [], 0
    for pref, bound, terms in cons:
        if -pref not in true:
            continue
        r, open_t = bound, []
        for lit, w in terms:
            if lit in true:
                r -= w
            elif -lit not in true:
                open_t.append((lit, w))
        if r < 0:
            violated += 1
        elif sum(w for _, w in open_t) > r:
            rows.append((r, open_t))
    return rows, violated


def infeasible(rows):
    if len(rows) < 2:
        return False
    vars_ = sorted({abs(l) for _, ts in rows for l, _ in ts})
    col = {v: k for k, v in enumerate(vars_)}
    A = np.zeros((len(rows), len(vars_)))
    b = np.zeros(len(rows))
    for i, (r, ts) in enumerate(rows):
        rhs = r
        for lit, w in ts:
            if lit > 0:
                A[i, col[lit]] += w
            else:
                A[i, col[-lit]] -= w
                rhs -= w
        b[i] = rhs
    res = linprog(np.zeros(len(vars_)), A_ub=A, b_ub=b, bounds=(0, 1), method="highs")
    return res.status == 2


def pair_found(rows):
    for i in range(len(rows)):
        ri, ti = rows[i]
        wi = dict(ti)
        for j in range(i + 1, len(rows)):
            rj, tj = rows[j]
            cancel = sum(min(wi[-l], w) for l, w in tj if -l in wi)
            if cancel > ri + rj:
                return True
    return False


def minimal_subset(rows):
    s = list(rows)
    k = 0
    while k < len(s):
        trial = s[:k] + s[k + 1:]
        if infeasible(trial):
            s = trial
        else:
            k += 1
    return len(s)


def analyze_run(job):
    inst, seed = job
    cons, total = read_constraints(RAW / f"{inst}_s{seed}.out")
    nodes = read_nodes(RAW / f"{inst}_s{seed}.nodes")
    prunable, sizes, pairs, violated_nodes, active_n = [], [], 0, 0, []
    for conf, level, ub, true in nodes:
        rows, violated = active_rows(cons, true)
        active_n.append(len(rows))
        if violated:
            violated_nodes += 1
        p = infeasible(rows)
        prunable.append(p)
        if p:
            if pair_found(rows):
                pairs += 1
                sizes.append(2)
            else:
                sizes.append(minimal_subset(rows))
    # the conflicts below the topmost prunable nodes
    below, start, lvl, ub0 = 0, None, None, None
    for (conf, level, ub, _), p in zip(nodes, prunable):
        if start is not None and (level < lvl or (lvl == 0 and ub != ub0)):
            below += conf - start
            start = None
        if start is None and p:
            start, lvl, ub0 = conf, level, ub
    if start is not None:
        below += (total if total is not None else nodes[-1][0]) - start
    n = len(nodes)
    row = {"instance": inst, "seed": seed, "constraints": len(cons), "nodes": n, "prunable": sum(prunable),
           "prunable_share": round(sum(prunable) / n, 4) if n else "", "violated_nodes": violated_nodes,
           "active_median": st.median(active_n) if active_n else "", "conflicts": total, "conflicts_below": below,
           "below_share": round(below / total, 4) if total else "", "pair_found": pairs,
           "size2": sizes.count(2), "size3": sizes.count(3), "size4_5": sum(1 for s in sizes if 4 <= s <= 5),
           "size6plus": sum(1 for s in sizes if s >= 6), "size_median": st.median(sizes) if sizes else ""}
    return row


def do_analyze(a):
    jobs = [(i, s) for i in INSTANCES for s in range(1, a.seeds + 1) if (RAW / f"{i}_s{s}.nodes").exists()]
    with ProcessPoolExecutor(max_workers=a.jobs) as ex:
        rows = list(ex.map(analyze_run, jobs))
    with open(CSV, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} runs analyzed; {CSV}")
    return 0


def do_report(a):
    rows = list(csv.DictReader(open(CSV)))
    print(f"{len(rows)} runs; nodes where an active constraint was already violated (must be 0): "
          f"{sum(int(r['violated_nodes']) for r in rows)}\n")
    def pooled(i, num, den):
        rr = [r for r in rows if r["instance"] == i]
        return sum(float(r[num]) for r in rr) / sum(float(r[den]) for r in rr), rr
    print("(a) Decision nodes where a sum of the active constraints prunes (no single one does), pooled over the seeds\n")
    print("| instance | nodes | prunable | share | per seed |")
    print("|---|---|---|---|---|")
    for i in INSTANCES:
        s, rr = pooled(i, "prunable", "nodes")
        print(f"| {i} | {sum(int(r['nodes']) for r in rr)} | {sum(int(r['prunable']) for r in rr)} | {s:.3f} | "
              + ", ".join(r["prunable_share"] for r in rr) + " |")
    print("\n(b) The search's conflicts below the topmost prunable nodes: what a perfect sum test would cut\n")
    print("| instance | share of the conflicts | per seed |")
    print("|---|---|---|")
    for i in INSTANCES:
        s, rr = pooled(i, "conflicts_below", "conflicts")
        print(f"| {i} | {s:.3f} | " + ", ".join(r["below_share"] for r in rr) + " |")
    print("\n(c) The constraints a pruning sum needs (minimal infeasible subsets), and the pair test with unit weights\n")
    print("| instance | 2 | 3 | 4-5 | 6+ | found by the pair test |")
    print("|---|---|---|---|---|---|")
    for i in INSTANCES:
        rr = [r for r in rows if r["instance"] == i]
        tot = sum(int(r["prunable"]) for r in rr) or 1
        c = {k: sum(int(r[k]) for r in rr) for k in ("size2", "size3", "size4_5", "size6plus", "pair_found")}
        print(f"| {i} | {c['size2'] / tot:.2f} | {c['size3'] / tot:.2f} | {c['size4_5'] / tot:.2f} | "
              f"{c['size6plus'] / tot:.2f} | {c['pair_found'] / tot:.2f} |")
    print("\nActive constraints per node (median), constraints in all:",
          ", ".join(f"{r['instance']} s{r['seed']} {r['active_median']}/{r['constraints']}" for r in rows))
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("run", "analyze"):
        p = sub.add_parser(name)
        p.add_argument("--seeds", type=int, default=3)
        p.add_argument("--jobs", type=int, default=4 if name == "run" else 6)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "analyze": do_analyze, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
