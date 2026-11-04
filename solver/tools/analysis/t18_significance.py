#!/usr/bin/env python3
"""Paired significance tests of failed vs failed-full in T18 stage 1.

  python3 tools/analysis/t18_significance.py results/t18_stage1.csv   (in solver/)

Per instance the better configuration is the one that solved it, else the
faster one if both solved, else the one that closed more of the search space.
Tests, all two-sided and paired by instance:
  solved   exact McNemar test on the instances only one configuration solved;
  time     Wilcoxon signed-rank test on log(search time) over the instances
           both solved;
  closed   sign test on the closed fraction over the instances both left open;
  overall  sign test on the better configuration over all instances.
"""
import csv
import math
import statistics as st
import sys
from collections import defaultdict

from scipy.stats import binomtest, wilcoxon

A, B = "failed", "failed-full"
SOLVED = ("OPTIMUM FOUND", "UNSATISFIABLE")


def sign_p(wins, losses):
    n = wins + losses
    return binomtest(wins, n, 0.5).pvalue if n else 1.0


def fmt_p(p):
    return f"{p:.1g}" if p < 0.01 else f"{p:.2f}"


def analyse(pairs):
    sa = [c[A]["status"] in SOLVED for c in pairs]
    sb = [c[B]["status"] in SOLVED for c in pairs]
    only_b = sum(b and not a for a, b in zip(sa, sb))
    only_a = sum(a and not b for a, b in zip(sa, sb))
    both = [c for c, a, b in zip(pairs, sa, sb) if a and b]
    logs = [math.log(float(c[B]["time_search"]) / float(c[A]["time_search"])) for c in both
            if float(c[A]["time_search"]) > 0 and float(c[B]["time_search"]) > 0]
    nonzero = [x for x in logs if x != 0]
    p_time = wilcoxon(nonzero).pvalue if len(nonzero) >= 2 else 1.0
    med = math.exp(st.median(logs)) if logs else float("nan")
    open_ = [c for c, a, b in zip(pairs, sa, sb) if not a and not b]
    more = sum(float(c[B]["progress"]) > float(c[A]["progress"]) for c in open_)
    less = sum(float(c[B]["progress"]) < float(c[A]["progress"]) for c in open_)
    wins = only_b + sum(x < 0 for x in logs) + more
    losses = only_a + sum(x > 0 for x in logs) + less
    return dict(n=len(pairs), only_b=only_b, only_a=only_a, p_solved=sign_p(only_b, only_a),
                both=len(both), faster=sum(x < 0 for x in logs), slower=sum(x > 0 for x in logs),
                ratio=med, p_time=p_time, open=len(open_), more=more, less=less,
                p_open=sign_p(more, less), wins=wins, losses=losses, p_all=sign_p(wins, losses))


def main():
    rows = list(csv.DictReader(open(sys.argv[1], newline="")))
    by = defaultdict(dict)
    for r in rows:
        by[r["set"], r["instance"]][r["config"]] = r
    sets = list(dict.fromkeys(r["set"] for r in rows))
    print(f"| set | n | solved only by {B} / {A} | p | both solved: faster / slower | "
          f"median time {B} ÷ {A} | p | both open: closed more / less | p | "
          f"better / worse overall | p |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
    groups = [(s, [c for (k, _), c in by.items() if k == s]) for s in sets]
    groups.append(("all", list(by.values())))
    for s, pairs in groups:
        r = analyse(pairs)
        print(f"| {s} | {r['n']} | {r['only_b']} / {r['only_a']} | {fmt_p(r['p_solved'])} | "
              f"{r['faster']} / {r['slower']} | {r['ratio']:.2f} | {fmt_p(r['p_time'])} | "
              f"{r['more']} / {r['less']} | {fmt_p(r['p_open'])} | "
              f"{r['wins']} / {r['losses']} | {fmt_p(r['p_all'])} |")
    # How close to the limit were the instances only one configuration solved?
    print("\nInstances only one configuration solved: the solver's wall time")
    for c in by.values():
        a, b = (c[x]["status"] in SOLVED for x in (A, B))
        if a != b:
            win, lose = (B, A) if b else (A, B)
            print(f"  {c[win]['set']:22} {c[win]['instance'].split('/')[-1]:28} solved by {win:11} in "
                  f"{float(c[win]['wall_time']):5.1f} s; {lose} closed {float(c[lose]['progress']):.3g}")


if __name__ == "__main__":
    main()
