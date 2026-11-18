#!/usr/bin/env python3
"""C20 (17 Nov): do MaxCDCL's conflicts happen in assignments that break our constraints? (solver/PLAN.md, C20)

    python3 -I tools/analysis/c20_trail.py --instance PATH --binary PATH TRAIL [TRAIL ...] [--csv OUT]

The fork's switch -acdc-conflict-trail=<file> writes one line at every conflict of the search: the conflict's
number, its kind (p: a clause false under propagation, s: the soft-conflict flag, l: the lookahead's bound), the
upper bound, the decision level and the value of each original variable (1, 0, or . unassigned). Run without
-acdc-encode, the file holds MaxCDCL's own search.

For every conflict the tool checks the partial assignment against every variable's constraint of Lemma 2.4' in
the fork's orientation (tools/analysis/c17_inventory.py): a constraint is broken when its preferred literal is
false and more than its bound of its terms are true. A conflict in an assignment that breaks a constraint lies in a
branch our constraints would have cut, at the latest at that conflict. The hypothesis of 17 Nov (pm1s_100.1: the
constraints find the optimum sooner but do not finish sooner): few conflicts lie in such branches, so the
constraints have little to cut where the search spends its time. The conflicts are split into three parts:
MaxCDCL's opening (it asks for solutions under caps that double, 2, 4, 8, ..., until one succeeds), the search
until it holds its final upper bound (the optimum), and the search after that. The recorded upper bound is MaxCDCL's
internal count (UB = falseLits.size()), offset from the printed cost: during the opening it is the cap, after it
the cost of the best solution. The highest value is the cap that succeeds; the opening, its search included, ends at
its first solution, the first conflict after it with a lower upper bound (C24, 18 Nov; the C20 report: until then the
opening ended where that cap's search began). The last part starts where the upper bound takes its last value.

With --rule "<switches of the fork>" it also gives the share for the constraints that rule keeps (the K lines of
-acdc-use, from a one-second run of the fork), next to the share for every variable's constraint.

Before it reads a trail, the tool checks its constraints against the fork's own (-acdc-encode -acdc-encode-dump:
the preferred literal and the bound of every variable) and stops on a difference. Only constraints whose terms are
literals are handled (Max 2-SAT without hard clauses, as pm1s_100.1); others stop the tool.
"""
import argparse
import csv
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import c17_inventory as inv  # noqa: E402
from wcnf import read as wcnf_read  # noqa: E402

KINDS = {"p": "a clause false under propagation", "s": "the soft-conflict flag", "l": "the lookahead's bound"}


def constraints(path):
    """The number of variables and every variable's constraint in the fork's orientation (no void ones)."""
    inst = wcnf_read(str(path))
    if any(w != 1 for w, _ in inst.soft):
        sys.exit(f"{path}: weighted soft clauses; the fork is unweighted")
    s = inv.setup(inst.num_vars, [tuple(c) for c in inst.hard], [tuple(c) for _, c in inst.soft])
    if s is None:
        sys.exit(f"{path}: the hard clauses fail at the root")
    cons = [c for c in s["cons"]["fork"] if not c.void]
    for c in cons:
        if c.conj or c.disj or c.esc:
            sys.exit(f"{path}: variable {c.var} has terms that are not literals; this tool handles literals only")
    return inst.num_vars, cons


def check_against_fork(binary, path, cons):
    """The fork's preferred literal and bound of every variable must be ours."""
    out = subprocess.run([str(binary), "-acdc-encode", "-acdc-encode-dump", "-cpu-lim=1", str(path)],
                         capture_output=True, text=True, timeout=120).stdout
    fork = {}
    for line in out.splitlines():
        f = line.split()
        if line.startswith("c acdc-enc var ") and len(f) >= 9 and f[5] == "pref" and f[7] == "bound":
            fork[int(f[3])] = (int(f[6]), int(f[8]))
    ours = {c.var: (c.lit, c.bound) for c in cons}
    if not fork:
        sys.exit("the fork printed no constraint (c acdc-enc var ... pref ... bound ...)")
    if fork != ours:
        diff = sorted(set(fork.items()) ^ set(ours.items()))[:5]
        sys.exit(f"the constraints differ from the fork's (variable, (pref, bound)): {diff}")
    return len(fork)


def kept_by_rule(binary, path, switches):
    """The preferred literals of the constraints the fork keeps under these switches (-acdc-use, K lines)."""
    with tempfile.TemporaryDirectory() as d:
        use = Path(d) / "use.txt"
        subprocess.run([str(binary), *shlex.split(switches), f"-acdc-use={use}", "-cpu-lim=1", str(path)],
                       capture_output=True, text=True, timeout=300)
        if not use.exists():
            sys.exit(f"the fork wrote no use file with {switches!r}")
        return {int(line.split()[2]) for line in use.read_text().splitlines() if line.startswith("K ")}


def read_trail(path, n):
    """The conflicts' kinds, upper bounds and decision levels, and the values: one row per conflict, 1 true,
    -1 false, 0 unassigned."""
    kinds, ubs, levels, rows = [], [], [], []
    with open(path, "rb") as fh:
        for line in fh:
            f = line.split()
            if len(f) != 5 or len(f[4]) != n:
                sys.exit(f"{path}: a line that is not '<conflict> <kind> <ub> <level> <{n} values>'")
            kinds.append(f[1].decode())
            ubs.append(int(f[2]))
            levels.append(int(f[3]))
            rows.append(f[4])
    a = np.frombuffer(b"".join(rows), dtype="S1").reshape(-1, n)
    vals = np.where(a == b"1", 1, np.where(a == b"0", -1, 0)).astype(np.int8)
    return np.array(kinds), np.array(ubs), np.array(levels), vals


def broken(vals, cons):
    """For every conflict (row), the number of constraints its partial assignment breaks."""
    def lit(x):
        col = vals[:, abs(x) - 1]
        return col if x > 0 else -col

    count = np.zeros(vals.shape[0], dtype=np.int32)
    for c in cons:
        true = np.zeros(vals.shape[0], dtype=np.int32)
        for x, w in c.lits.items():
            true += w * (lit(x) == 1)
        count += (lit(c.lit) == -1) & (true > c.bound)
    return count


def phases(ubs):
    """The opening (the caps, the one that succeeds included, until its first solution), the search until the final
    upper bound, and after it."""
    m = len(ubs)
    top = int(np.argmax(ubs))
    lower = np.nonzero(ubs[top:] < ubs[top])[0]
    start = top + int(lower[0]) if len(lower) else m  # no solution: the whole run is the opening
    differ = np.nonzero(ubs != ubs[-1])[0]
    last = int(differ[-1]) + 1 if len(differ) else 0
    last = max(last, start)
    i = np.arange(m)
    return i < start, (i >= start) & (i < last), i >= last


def share(mask, sub):
    n = int(sub.sum())
    return n, (int((mask & sub).sum()) / n if n else float("nan"))


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--instance", required=True)
    ap.add_argument("--binary", required=True, help="the fork, to check the constraints against its dump")
    ap.add_argument("--csv", help="write one row per trail here")
    ap.add_argument("--rule", help="the fork's switches of a rule, with -acdc-encode: also its constraints' share")
    ap.add_argument("trails", nargs="+")
    a = ap.parse_args(argv[1:])
    n, cons = constraints(a.instance)
    k = check_against_fork(a.binary, a.instance, cons)
    rule = None
    if a.rule:
        kept = kept_by_rule(a.binary, a.instance, a.rule)
        rule = [c for c in cons if c.lit in kept]
        if len(rule) != len(kept):
            sys.exit(f"the rule keeps {len(kept)} constraints, {len(rule)} of them found among ours")
    print(f"{Path(a.instance).name}: {n} variables, {len(cons)} constraints, the same as the fork's ({k})"
          + (f"; the rule keeps {len(rule)}" if rule is not None else "") + "\n")
    print("| trail | conflicts | in an assignment that breaks a constraint | opening | until the optimum | "
          "after it | by kind (p / s / l) | constraints broken, mean where any | variables set at a conflict, median |")
    print("|---|---:|---:|---:|---:|---:|---|---:|---:|")
    out = []
    for t in a.trails:
        kinds, ubs, levels, vals = read_trail(t, n)
        cnt = broken(vals, cons)
        hit = cnt > 0
        opening, until, after = phases(ubs)
        n_all, s_all = share(hit, np.ones_like(hit))
        n_op, s_op = share(hit, opening)
        n_bef, s_bef = share(hit, until)
        n_aft, s_aft = share(hit, after)
        by_kind = " / ".join(f"{share(hit, kinds == k)[1]:.1%} of {share(hit, kinds == k)[0]}" for k in "psl")
        mean = float(cnt[hit].mean()) if hit.any() else 0.0
        depth = int(np.median((vals != 0).sum(axis=1)))
        print(f"{Path(t).name}: the search starts at conflict {int(np.argmax(~opening)) + 1} (upper bound "
              f"{int(ubs.max())}); the final upper bound {int(ubs[-1])} holds from conflict "
              f"{int(np.argmax(after)) + 1}", file=sys.stderr)
        print(f"| {Path(t).name} | {n_all} | {s_all:.1%} | {s_op:.1%} of {n_op} | {s_bef:.1%} of {n_bef} | "
              f"{s_aft:.1%} of {n_aft} | {by_kind} | {mean:.2f} | {depth} of {n} |")
        extra = {}
        if rule is not None:
            rhit = broken(vals, rule) > 0
            extra = dict(rule_kept=len(rule), rule_share=f"{share(rhit, np.ones_like(rhit))[1]:.4f}",
                         rule_after=f"{share(rhit, after)[1]:.4f}")
            print(f"  the rule's {len(rule)} constraints: {share(rhit, np.ones_like(rhit))[1]:.1%} of all conflicts, "
                  f"{share(rhit, after)[1]:.1%} after the optimum")
        out.append(dict(**extra, trail=Path(t).name, conflicts=n_all, broken_share=f"{s_all:.4f}", opening=n_op,
                        broken_opening=f"{s_op:.4f}", until_optimum=n_bef, broken_until=f"{s_bef:.4f}",
                        after_optimum=n_aft, broken_after=f"{s_aft:.4f}", mean_broken=f"{mean:.3f}", set_median=depth,
                        final_ub=int(ubs[-1])))
    if a.csv:
        with open(a.csv, "w", newline="") as fh:
            w = csv.DictWriter(fh, fieldnames=list(out[0]))
            w.writeheader()
            w.writerows(out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
