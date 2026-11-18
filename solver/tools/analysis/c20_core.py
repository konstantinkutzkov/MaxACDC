#!/usr/bin/env python3
"""C20 (17 Nov), branching first on a group of variables, step 1 (solver/PLAN.md, C20): are there small groups of
variables whose constraints rule out most of the group's assignments?

    python3 -I tools/analysis/c20_core.py --instance PATH --binary PATH [--sizes 10 15 20 30 40 50 100] [--csv OUT]

The user (17 Nov): "If we have a small core of constraints that is satisfiable by a small number of assignments, we
can branch early on these constraints and cut branches closer to the root". If the search decides the variables of a
group S first, an assignment of S that already breaks one of our constraints (its preferred literal false and more
than its bound of its terms true, counting only the terms over S) is cut at depth |S|. For a group S the tool gives
the share of its 2^|S| assignments that break none: exactly up to 20 variables, else from random assignments of S.
log2 of its inverse is the number of levels of the tree that the constraints save at that depth. Propagation is not
counted: an assignment of S that breaks no constraint may still force variables outside S.

Groups: from every variable, grown one variable at a time by the one that gives the most constraints that S alone can
break (their variable in S, and terms over S of more weight than the bound), ties by the most term weight inside S;
for comparison, random groups of the same size. The constraints are checked against the fork's own
(tools/analysis/c20_trail.py, which also limits them to terms that are literals).
"""
import argparse
import csv
import math
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c20_trail as T  # noqa: E402

EXACT = 20  # up to this many variables, every assignment of the group


def weights(cons, n):
    """W[v][u]: the weight of the terms over variable u in the constraint of variable v (0-based); the bounds."""
    W = np.zeros((n, n), dtype=np.int32)
    b = np.full(n, np.iinfo(np.int32).max // 2, dtype=np.int64)  # a variable without a constraint can never break
    for c in cons:
        v = abs(c.lit) - 1
        b[v] = c.bound
        for x, w in c.lits.items():
            W[v, abs(x) - 1] += w
    return W, b


def grow(seed, W, b, kmax):
    """The group grown from seed, as a list in the order of growth."""
    n = W.shape[0]
    S, inS = [seed], np.zeros(n, dtype=bool)
    inS[seed] = True
    inside = W[:, seed].astype(np.int64).copy()  # weight of each constraint's terms over S
    while len(S) < kmax:
        cand = np.nonzero(~inS)[0]
        new_inside = inside[:, None] + W[:, cand]  # n x candidates
        member = inS[:, None] | (np.arange(n)[:, None] == cand[None, :])
        count = ((new_inside > b[:, None]) & member).sum(axis=0)
        mass = np.where(member, new_inside, 0).sum(axis=0)
        u = int(cand[np.lexsort((-mass, -count))[0]])
        S.append(u)
        inS[u] = True
        inside += W[:, u]
    return S


def surviving(S, cons, rng, samples):
    """The share of the assignments of S that break none of our constraints; the constraints S can break; exact?"""
    S = list(S)
    pos = {v: i for i, v in enumerate(S)}
    k = len(S)
    cs = []
    for c in cons:
        v = abs(c.lit) - 1
        if v in pos and sum(w for x, w in c.lits.items() if abs(x) - 1 in pos) > c.bound:
            cs.append(c)
    if not cs:
        return 1.0, 0, True
    exact = k <= EXACT
    if exact:
        rows = np.arange(2 ** k, dtype=np.uint32)
        vals = (((rows[:, None] >> np.arange(k, dtype=np.uint32)) & 1).astype(np.int8) * 2 - 1)
    else:
        vals = rng.integers(0, 2, size=(samples, k), dtype=np.int8) * 2 - 1
    ok = np.ones(vals.shape[0], dtype=bool)
    for c in cs:
        p = c.lit
        pv = vals[:, pos[abs(p) - 1]] * (1 if p > 0 else -1)
        true = np.zeros(vals.shape[0], dtype=np.int32)
        for x, w in c.lits.items():
            if abs(x) - 1 in pos:
                true += w * ((vals[:, pos[abs(x) - 1]] * (1 if x > 0 else -1)) == 1)
        ok &= ~((pv == -1) & (true > c.bound))
    return float(ok.mean()), len(cs), exact


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--instance", required=True)
    ap.add_argument("--binary", required=True, help="the fork, to check the constraints against its dump")
    ap.add_argument("--sizes", type=int, nargs="+", default=[10, 15, 20, 30, 40, 50, 100])
    ap.add_argument("--samples", type=int, default=200_000, help="random assignments of a group over 20 variables")
    ap.add_argument("--random-groups", type=int, default=100)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--csv")
    a = ap.parse_args(argv[1:])
    n, cons = T.constraints(a.instance)
    T.check_against_fork(a.binary, a.instance, cons)
    W, b = weights(cons, n)
    rng = np.random.default_rng(a.seed)
    sizes = sorted(k for k in set(a.sizes) if 1 <= k <= n)
    grown = {s: grow(s, W, b, max(sizes)) for s in range(n)}
    print(f"{Path(a.instance).name}: {n} variables, {len(cons)} constraints, the same as the fork's. A group of k "
          "variables decided first: the share of its 2^k assignments that break none of our constraints (exact up to "
          f"{EXACT} variables, else {a.samples:,} random assignments), and the levels of the tree this saves at depth "
          "k, log2 of its inverse. Best: over the groups grown from each of the variables; random: the median of "
          f"{a.random_groups} random groups.\n")
    print("| k | best group: share left | its breakable constraints | levels saved | assignments left | "
          "random groups: share left (median) |")
    print("|---:|---:|---:|---:|---:|---:|")
    rows = []
    for k in sizes:
        best = None
        for s in range(n):
            S = grown[s][:k]
            f, nb, exact = surviving(S, cons, rng, a.samples)
            if best is None or (f, -nb) < (best[0], -best[1]):
                best = (f, nb, exact, s)
        f, nb, exact, s = best
        if not exact:  # the best group again, with ten times the assignments
            f, nb, exact = surviving(grown[s][:k], cons, rng, 10 * a.samples)
        rand = sorted(surviving(rng.choice(n, size=k, replace=False), cons, rng, a.samples)[0]
                      for _ in range(a.random_groups))
        med = rand[len(rand) // 2]
        floor = 1 / (10 * a.samples)
        shown = f"{f:.2e}" if f > 0 else f"< {floor:.0e}"
        levels = math.log2(1 / f) if f > 0 else math.log2(1 / floor)
        left = f"{f * 2 ** k:.3g}" if f > 0 else f"< {floor * 2 ** k:.3g}"
        print(f"| {k} | {shown}{'' if exact else ' (sampled)'} | {nb} | {'> ' if f == 0 else ''}{levels:.1f} | "
              f"{left} | {med:.2e} |")
        rows.append(dict(k=k, best_share=f"{f:.6g}", exact=int(exact), breakable=nb, levels=f"{levels:.2f}",
                         seed_var=s + 1, random_median=f"{med:.6g}"))
    if a.csv:
        with open(a.csv, "w", newline="") as fh:
            w = csv.DictWriter(fh, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
