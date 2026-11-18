#!/usr/bin/env python3
"""C25, step 1 (18 Nov): how often each constraint would cut MaxCDCL's recorded search, against the size of its
encoding; no solver runs (solver/PLAN.md, C25).

    python3 -I tools/analysis/c25_usefulness.py [--csv OUT]

The conflict trails of C20 (results/raw/c20_trail/, MaxCDCL's own search: the value of every variable at every
conflict) on the seven Max 2-SAT and Max-Cut instances of the progress set and on pm1s_100.1 (seeds 1 to 3). For each
constraint (Lemma 2.4', the fork's orientation; tools/analysis/c20_trail.py, which handles constraints whose terms are
literals): the conflicts whose partial assignment breaks it, over the whole run and after the optimum, and those that
no other constraint breaks. Its size: the estimate by which the budget chooses, clauses plus auxiliary variables of
the smallest exact form (the solver's encChooseForm and encSelect, mirrored with tools/analysis/c18_sizes.py).

The current settings, mirrored: without hard clauses no delay gate and no order by degree, so the constraints are
taken by their size, then their variable, while the sum fits in 1 times the soft clauses (first fit). The mirror is
checked against the solver's own counts (budget_kept and budget_used in its `c acdc-encode` line on the progress set).

For each instance: the share of conflicts that some kept constraint breaks (the screen of C20), against what the same
budget could cover if the constraints were chosen by what they break (greedy: the most newly covered conflicts per
unit of size; in-sample, so an upper bound for a rule known before the search), and what every constraint covers. On
pm1s_100.1 the greedy choice is also made on seeds 1 and 2 and scored on seed 3. Then which properties known before
the search go with how often a constraint is broken: its number of terms, its bound, its delay (the bound after
dividing by the gcd of the weights, plus 1: the literals to set before it can act) and its size (Spearman's rank
correlation over the constraints).
"""
import argparse
import csv
import json
import math
import re
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c18_sizes as S  # noqa: E402
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c20_trail as T  # noqa: E402

RES = D.RES
TRAILS = RES / "raw" / "c20_trail"
PLAIN_CAP = 1_000_000  # core/AcdcEncode.cc


def form_size(c):
    """The solver's estimate of a constraint whose terms are literals: its smallest exact form, clauses plus
    auxiliary variables (encChooseForm), with the weights and the bound divided by the gcd of the weights."""
    g = 0
    for w in c.lits.values():
        g = math.gcd(g, w)
    w = sorted((x // g for x in c.lits.values()), reverse=True)
    b = c.bound // g
    if b < 0:
        return 1
    cl, aux, _ = S.gte_build(w, b)
    size = cl + 1 + aux  # the guard clause
    n = len(w)
    if all(x == 1 for x in w) and b >= 1 and 2 * n * b + n - 3 * b - 1 + b * (n - 1) < size:
        size = 2 * n * b + n - 3 * b - 1 + b * (n - 1)
    plain = S.plain_count(w, b)
    return plain if plain <= PLAIN_CAP and plain <= size else size


def delay(c):
    g = 0
    for w in c.lits.values():
        g = math.gcd(g, w)
    return c.bound // g + 1


def kept(cons, sizes, cap):
    """The current settings without hard clauses: by size, then variable, first fit within cap."""
    out, used = [], 0
    for j in sorted(range(len(cons)), key=lambda j: (sizes[j], abs(cons[j].lit))):
        if used + sizes[j] <= cap:
            out.append(j)
            used += sizes[j]
    return sorted(out), used


def broken_matrix(vals, cons):
    """B[i, j]: conflict i breaks constraint j."""
    def lit(x):
        col = vals[:, abs(x) - 1]
        return col if x > 0 else -col

    B = np.zeros((vals.shape[0], len(cons)), dtype=bool)
    for j, c in enumerate(cons):
        true = np.zeros(vals.shape[0], dtype=np.int32)
        for x, w in c.lits.items():
            true += w * (lit(x) == 1)
        B[:, j] = (lit(c.lit) == -1) & (true > c.bound)
    return B


def coverage(B, cols, rows):
    if not len(cols) or not rows.any():
        return 0.0
    return float(B[np.ix_(rows, cols)].any(axis=1).mean())


def greedy(B, sizes, cap, rows):
    """Constraints by the most newly covered conflicts (in rows) per unit of size, within cap."""
    covered = np.zeros(int(rows.sum()), dtype=bool)
    Bs = B[rows]
    left, out, used = set(range(B.shape[1])), [], 0
    while True:
        best, gain = None, 0.0
        for j in left:
            if used + sizes[j] > cap:
                continue
            g = int((Bs[:, j] & ~covered).sum()) / sizes[j]
            if g > gain:
                best, gain = j, g
        if best is None:
            return out
        out.append(best)
        used += sizes[best]
        covered |= Bs[:, best]
        left.discard(best)


def spearman(x, y):
    """Spearman's rank correlation with ties ranked by their mean; nan when either side is constant."""
    def ranks(v):
        v = np.asarray(v, dtype=float)
        order = np.argsort(v, kind="stable")
        r = np.empty(len(v))
        r[order] = np.arange(len(v), dtype=float)
        for u in np.unique(v):  # ties get their mean rank
            m = v == u
            r[m] = r[m].mean()
        return r
    rx, ry = ranks(x), ranks(y)
    if rx.std() == 0 or ry.std() == 0:
        return float("nan")
    return float(np.corrcoef(rx, ry)[0, 1])


def fork_counts(path):
    """(budget_kept, budget_used) of the solver's own run of the current settings on the progress set, seed 1."""
    f = RES / "raw" / "c19_progress_c20_base" / "out" / D.raw_name(path, 1)
    m = re.search(r"^c acdc-encode (\{.*\})", f.read_text(errors="replace"), re.M) if f.exists() else None
    if not m:
        return None
    d = json.loads(m.group(1))
    return d.get("budget_kept"), d.get("budget_used")


def instances():
    """(path, [trail files]) of the instances with trails."""
    out = []
    for _, path, _ in P.PROGRESS:
        name = Path(path).name.replace(".wcnf", "")
        trails = sorted(TRAILS.glob(f"{name}.s*.trail"))
        if trails:
            out.append((path, trails))
    return out


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--csv", help="one row per constraint and trail")
    a = ap.parse_args(argv[1:])
    rows_out, summary, held = [], [], None
    for path, trails in instances():
        inst = D.REPO / path
        n, cons = T.constraints(inst)
        nsoft = len([1 for _ in open(inst) if _.strip() and not _.startswith(("c", "p", "h"))])
        sizes = [form_size(c) for c in cons]
        keep, used = kept(cons, sizes, nsoft)
        fork = fork_counts(path)
        mats = []
        for t in trails:
            kinds, ubs, levels, vals = T.read_trail(t, n)
            B = broken_matrix(vals, cons)
            _, _, after = T.phases(ubs)
            mats.append((t, B, after))
            allc = list(range(len(cons)))
            g_after = greedy(B, sizes, nsoft, after)
            g_all = greedy(B, sizes, nsoft, np.ones(len(ubs), dtype=bool))
            hits = B[after].sum(axis=0)
            alone = (B[after] & (B[after].sum(axis=1, keepdims=True) == 1)).sum(axis=0)
            props = dict(terms=[len(c.lits) for c in cons], bound=[c.bound for c in cons], delay=[delay(c) for c in cons],
                         size=sizes)
            summary.append(dict(
                trail=t.name, n=len(cons), kept=len(keep), used=used, cap=nsoft, fork=fork, all_size=sum(sizes),
                kept_after=coverage(B, keep, after), greedy_after=coverage(B, g_after, after), greedy_k=len(g_after),
                every_after=coverage(B, allc, after), kept_all=coverage(B, keep, np.ones(len(ubs), dtype=bool)),
                greedy_all=coverage(B, g_all, np.ones(len(ubs), dtype=bool)),
                every_all=coverage(B, allc, np.ones(len(ubs), dtype=bool)), after_n=int(after.sum()),
                overlap=len(set(keep) & set(g_after)),
                rho={k: spearman(v, hits) for k, v in props.items()}))
            for j, c in enumerate(cons):
                rows_out.append([t.name, abs(c.lit), c.lit, len(c.lits), c.bound, delay(c), sizes[j], int(j in keep),
                                 int(B[:, j].sum()), int(hits[j]), int(alone[j])])
        if len(mats) == 3:  # pm1s_100.1: choose on seeds 1 and 2, score on seed 3
            Bfit = np.vstack([mats[0][1][mats[0][2]], mats[1][1][mats[1][2]]])
            pick = greedy(Bfit, sizes, nsoft, np.ones(Bfit.shape[0], dtype=bool))
            t3, B3, after3 = mats[2]
            held = (t3.name, coverage(B3, pick, after3), coverage(B3, keep, after3), len(pick))
    print("Shares of MaxCDCL's conflicts after the optimum (and over the whole run) whose assignment breaks some constraint "
          "of a set: the set the current settings keep; the set the same budget keeps when chosen by what the constraints "
          "break (greedy, in-sample); every constraint.\n")
    print("| trail | constraints kept (the solver's own count, size used) | budget: soft clauses / every constraint's size | "
          "after the optimum: kept / greedy (its count, shared with kept) / every | whole run: kept / greedy / every |")
    print("|---|---|---|---|---|")
    for s in summary:
        f = s["fork"]
        fk = "" if not f else (" = the solver's" if f == (s["kept"], s["used"]) else f" (the solver: {f[0]}, {f[1]})")
        print(f"| {s['trail']} | {s['kept']} of {s['n']}, size {s['used']}{fk} | {s['cap']} / {s['all_size']} | "
              f"{s['kept_after']:.1%} / {s['greedy_after']:.1%} ({s['greedy_k']}, {s['overlap']}) / {s['every_after']:.1%} "
              f"of {s['after_n']:,} | {s['kept_all']:.1%} / {s['greedy_all']:.1%} / {s['every_all']:.1%} |")
    if held:
        print(f"\npm1s_100.1, the greedy choice of seeds 1 and 2 ({held[3]} constraints) on seed 3 after the optimum: "
              f"{held[1]:.1%}, the current settings' {held[2]:.1%}")
    print("\nSpearman's rank correlation, over the constraints, of how often a constraint is broken after the optimum "
          "with properties known before the search:\n")
    print("| trail | terms | bound | delay | size |")
    print("|---|---:|---:|---:|---:|")
    for s in summary:
        r = s["rho"]
        print(f"| {s['trail']} | " + " | ".join("all equal" if math.isnan(r[k]) else f"{r[k]:+.2f}"
                                              for k in ("terms", "bound", "delay", "size")) + " |")
    if a.csv:
        with open(a.csv, "w", newline="") as fh:
            w = csv.writer(fh)
            w.writerow(["trail", "var", "pref", "terms", "bound", "delay", "size", "kept", "broken_all", "broken_after",
                        "broken_after_alone"])
            w.writerows(rows_out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
