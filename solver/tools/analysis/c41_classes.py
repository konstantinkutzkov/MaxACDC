#!/usr/bin/env python3
"""C41 (21 Nov): weight classes for wide weighted constraints, measured on Biq Mac's Ising chains. No solver runs.

    python3 -I tools/analysis/c41_classes.py [--samples 2000] [--seed 1] [--names ising2.5-100_5555 ...]

The user, 21 Nov: "Can we obtain from a weighted constraint a set of unweighted constraints (...)? Then convert those
to clauses using the encoding that we already have?", then "Yes, write it up and measure it on the chains"
(notes/c41_weight_classes.md).

A counting constraint "G, or the true terms weigh at most B" (G: the preferred literal and the escapes) with term
weights w1 >= w2 >= ... A class encoding with parameters (h, r, f):
  - the h heaviest terms stay exact, each a class of its own;
  - the other terms of weight at least f * B go into classes of ratio r below the heaviest of them (class k holds
    the weights in (w_top / r^(k+1), w_top / r^k]), each rounded down to the lightest weight in its class;
  - lighter terms are dropped.
Each class of two or more terms gets a unary counter, "at least j terms of the class are true", for j up to the
largest count any clause needs; one clause per minimal combination of counts whose rounded weight exceeds B. Rounding
down and dropping only weaken the constraint, so every encoding here is exact. h = 12 with nothing below the 12th
term is the cut of WMaxACDC and tools/acdcw.py (the plain form over the 12 heaviest terms); "plain-k" is the plain
form over the k heaviest terms.

Measured per constraint, for the constraints of both kinds that tools/acdcw.py builds on each chain:
  - size: the clauses (one per minimal combination, plus the counters' clauses, about 2 n K for a class of n terms
    counted up to K, as Sinz's sequential counter) and the helper variables (about n K per counter);
  - strength: random assignments of the terms, each true with probability 1/2 (as a random cut gives in Max-Cut).
    Among those that violate the weighted constraint, the share the encoding also forbids (its rounded weight exceeds
    B): over all of them, and over the near misses, whose weight exceeds B by at most 2% of the total weight.
Prints a table per group of chains and writes results/c41_classes.csv (one row per chain and encoding).
"""
from __future__ import annotations

import argparse
import csv
import math
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import acdcw as A  # noqa: E402
from wcnf import read  # noqa: E402

SOLVER = HERE.parents[1]
ISING = SOLVER.parent / "data" / "converted" / "c07" / "ising"
OUT_CSV = SOLVER / "results" / "c41_classes.csv"
CAP = 1_000_000  # minimal combinations counted at most
NEAR = 0.02      # a near miss: the weight exceeds B by at most this share of the total weight

# (label, kind, parameters)
ENCODINGS = [
    ("plain-12", "plain", 12),
    ("plain-16", "plain", 16),
    ("plain-20", "plain", 20),
    ("classes r=2 f=1/1024", "classes", (0, 2.0, 1 / 1024)),
    ("top 4 + classes r=2 f=1/1024", "classes", (4, 2.0, 1 / 1024)),
    ("top 12 + classes r=2 f=1/64", "classes", (12, 2.0, 1 / 64)),
    ("top 12 + classes r=2 f=1/1024", "classes", (12, 2.0, 1 / 1024)),
    ("top 12 + classes r=4 f=1/1024", "classes", (12, 4.0, 1 / 1024)),
]
# A budget rule: the first encoding where its clauses plus helpers stay within the budget, else the second.
BUDGETS = [("top 12 + classes r=2 f=1/1024, else plain-12 (budget 1,000)", "top 12 + classes r=2 f=1/1024",
            "plain-12", 1000),
           ("top 12 + classes r=2 f=1/1024, else plain-12 (budget 10,000)", "top 12 + classes r=2 f=1/1024",
            "plain-12", 10000)]
LABELS = [e[0] for e in ENCODINGS] + [b[0] for b in BUDGETS]


def classes_of(ws, bound, h, r, f):
    """The classes (n, rounded weight) heaviest first, and each term's rounded weight (0 when dropped)."""
    rounded = [0] * len(ws)
    out = []
    for i in range(min(h, len(ws))):
        out.append((1, ws[i]))
        rounded[i] = ws[i]
    tail = [i for i in range(h, len(ws)) if ws[i] >= f * bound]
    if tail:
        top = ws[tail[0]]
        groups = {}
        for i in tail:
            k = int(math.floor(math.log(top / ws[i], r) + 1e-12))
            groups.setdefault(k, []).append(i)
        for k in sorted(groups):
            m = min(ws[i] for i in groups[k])
            out.append((len(groups[k]), m))
            for i in groups[k]:
                rounded[i] = m
    return out, rounded


def combinations(cls, bound, cap=CAP):
    """The minimal combinations of counts (sorted by rounded weight, heaviest first) whose weight exceeds bound: a
    prefix of counts over heavier classes weighing at most bound, then the fewest of the next class used that exceed
    it. Returns the count (up to cap + 1) and, per class, the largest count any combination uses."""
    cls = sorted(cls, key=lambda t: -t[1])
    n = len(cls)
    suffix = [0] * (n + 1)
    for i in range(n - 1, -1, -1):
        suffix[i] = suffix[i + 1] + cls[i][0] * cls[i][1]
    need = [0] * n
    count = 0

    def rec(i, s, used):
        nonlocal count
        # choose the lightest class used: some c >= i, with the counts before c fixed by the recursion
        for c in range(i, n):
            if count > cap:
                return
            if s + suffix[c] <= bound:
                return
            nc, mc = cls[c]
            j = (bound - s) // mc + 1  # the fewest of class c that exceed the bound
            if j <= nc:
                count += 1
                need[c] = max(need[c], j)
                for cc, jj in used:
                    need[cc] = max(need[cc], jj)
            # or use some of class c (fewer than j, at least 1) and go on to lighter classes
            for jj in range(1, min(nc, j - 1) + 1):
                used.append((c, jj))
                rec(c + 1, s + jj * mc, used)
                used.pop()
                if count > cap:
                    return

    rec(0, 0, [])
    return count, [(cls[c][0], need[c]) for c in range(n)]


def size_of(cls, bound):
    count, needs = combinations(cls, bound)
    clauses = count
    helpers = 0
    for nc, k in needs:
        if nc >= 2 and k >= 1:
            clauses += 2 * nc * k
            helpers += nc * k
    return count, clauses, helpers


def measure(c, rng, samples):
    ws = c.weights()
    w = np.array(ws, dtype=np.float64)
    total = float(w.sum())
    x = (rng.random((samples, len(ws))) < 0.5).astype(np.float64)
    full = x @ w
    viol = full > c.bound
    near = viol & (full - c.bound <= NEAR * total)
    out = {}
    for label, kind, p in ENCODINGS:
        if kind == "plain":
            k = min(p, len(ws))
            cls = [(1, ws[i]) for i in range(k)]
            rounded = ws[:k] + [0] * (len(ws) - k)
        else:
            cls, rounded = classes_of(ws, c.bound, *p)
        count, clauses, helpers = size_of(cls, c.bound)
        caught = (x @ np.array(rounded, dtype=np.float64)) > c.bound
        out[label] = dict(over=count > CAP, clauses=clauses, helpers=helpers,
                          viol=int(viol.sum()), caught=int((caught & viol).sum()),
                          near=int(near.sum()), near_caught=int((caught & near).sum()))
    for label, first, second, budget in BUDGETS:
        o = out[first]
        out[label] = o if not o["over"] and o["clauses"] + o["helpers"] <= budget else out[second]
    return len(ws), out


def add(g, per):
    for label, s in per.items():
        for k in ("n", "over", "viol", "caught", "near", "near_caught"):
            g[label][k] += s[k]
        g[label]["clauses"] += s["clauses"]
        g[label]["helpers"] += s["helpers"]
        g[label]["files"] += 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--samples", type=int, default=2000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--names", nargs="*")
    a = ap.parse_args(argv[1:])
    names = a.names or sorted(p.name[:-len(".wcnf")] for p in ISING.glob("ising*.wcnf")
                              if not p.name.endswith(".acdcw.wcnf"))
    rng = np.random.default_rng(a.seed)
    rows, groups = [], {}
    for name in names:
        inst = read(str(ISING / f"{name}.wcnf"))
        hard, soft, _ = A.clean(inst)
        an = A.analyze(inst.num_vars, hard, soft, nonstrict=True)
        cons = [c for c in an.cons if c.kind == "counting"]
        per = {label: dict(n=0, over=0, clauses=[], helpers=[], viol=0, caught=0, near=0, near_caught=0)
               for label in LABELS}
        terms = []
        for c in cons:
            d, out = measure(c, rng, a.samples)
            terms.append(d)
            for label, o in out.items():
                s = per[label]
                s["n"] += 1
                s["over"] += o["over"]
                s["clauses"].append(o["clauses"])
                s["helpers"].append(o["helpers"])
                for k in ("viol", "caught", "near", "near_caught"):
                    s[k] += o[k]
        group = name.split("-")[0] + "-" + name.split("-")[1].split("_")[0]
        for key in (group, "all chains of power " + name.split("-")[0][len("ising"):]):
            g = groups.setdefault(key, {label: dict(n=0, over=0, clauses=[], helpers=[], viol=0, caught=0, near=0,
                                                    near_caught=0, files=0) for label in LABELS})
            add(g, per)
        for label, s in per.items():
            rows.append(dict(instance=name, encoding=label, constraints=s["n"], over_cap=s["over"],
                             terms_median=int(np.median(terms)), clauses_median=int(np.median(s["clauses"])),
                             clauses_max=int(max(s["clauses"])), clauses_total=int(sum(s["clauses"])),
                             helpers_total=int(sum(s["helpers"])),
                             caught=round(s["caught"] / max(1, s["viol"]), 4),
                             near_caught=round(s["near_caught"] / max(1, s["near"]), 4)))
        print(f"  {name}: {len(cons)} constraints, terms median {int(np.median(terms))}", flush=True)
    OUT_CSV.parent.mkdir(parents=True, exist_ok=True)
    with open(OUT_CSV, "w", newline="") as fh:
        wr = csv.DictWriter(fh, fieldnames=list(rows[0]))
        wr.writeheader()
        wr.writerows(rows)
    for group in sorted(groups):
        print(f"\n{group} (constraints: {groups[group]['plain-12']['n']})")
        print("| encoding | clauses per constraint: median / 90% / max | clauses and helpers per file | "
              "over the cap | violations caught | near misses caught |")
        print("|---|---|---:|---:|---:|---:|")
        for label in LABELS:
            s = groups[group][label]
            cl = sorted(s["clauses"])
            per_file = (sum(s["clauses"]) + sum(s["helpers"])) / max(1, s["files"])
            print(f"| {label} | {int(np.median(cl))} / {cl[int(0.9 * (len(cl) - 1))]} / {cl[-1]} | "
                  f"{per_file:,.0f} | {s['over']} | {s['caught'] / max(1, s['viol']):.3f} | "
                  f"{s['near_caught'] / max(1, s['near']):.3f} |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
