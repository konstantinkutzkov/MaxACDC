#!/usr/bin/env python3
"""Plain and weight-based degree of the T18 instances against the gain from C(v).

  python3 tools/analysis/t18_degree.py results/t18_stage1.csv [OUT.csv]   (in solver/)

Per variable v, the weight W(v, u) to a neighbor u is the total weight of the
soft clauses that contain both. The plain degree counts the neighbors. The
effective degree counts them by their share of v's weight:
(sum_u W(v, u))^2 / sum_u W(v, u)^2, which equals the plain degree when all
the weights are equal and is small when a few neighbors carry most of the
weight. The decisive degree is the least number of the heaviest neighbors
that carry half of v's weight. Per instance: the median over the variables
with a neighbor. OUT.csv, if given, gets one row per instance.
"""
import csv
import statistics as st
import sys
from collections import defaultdict
from pathlib import Path

from scipy.stats import mannwhitneyu, spearmanr

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "solver" / "tools"))
import wcnf  # noqa: E402

SOLVED = ("OPTIMUM FOUND", "UNSATISFIABLE")
TERMINAL = ("prunes_hard", "prunes_constraint", "prunes_sum", "prunes_ub", "prunes_subsets", "improvements")


def degrees(inst):
    nbr = [defaultdict(int) for _ in range(inst.num_vars + 1)]
    for w, lits in inst.soft:
        vs = sorted({abs(l) for l in lits})
        for v in vs:
            for u in vs:
                if u != v:
                    nbr[v][u] += w
    plain, eff, dec = [], [], []
    for d in nbr:
        if not d:
            continue
        ws = sorted(d.values(), reverse=True)
        total = sum(ws)
        plain.append(len(ws))
        eff.append(total * total / sum(x * x for x in ws))
        acc = 0
        for k, x in enumerate(ws, 1):
            acc += x
            if 2 * acc >= total:
                dec.append(k)
                break
    max_len = max((len(lits) for _, lits in inst.soft), default=0)
    return st.median(plain), st.median(eff), st.median(dec), max_len


def outcome(a, b):
    """+1 if b (failed-full) is better than a (failed), -1 if worse, 0 if equal."""
    sa, sb = a["status"] in SOLVED, b["status"] in SOLVED
    if sa != sb:
        return 1 if sb else -1
    if sa:
        ta, tb = float(a["time_search"]), float(b["time_search"])
        return (tb < ta) - (tb > ta)
    pa, pb = float(a["progress"]), float(b["progress"])
    return (pb > pa) - (pb < pa)


def main():
    runs = defaultdict(dict)
    with open(sys.argv[1], newline="") as f:
        for r in csv.DictReader(f):
            runs[r["instance"]][r["config"]] = r
    rows = []
    with open(REPO / "data" / "sets.csv", newline="") as f:
        for s in csv.DictReader(f):
            key = "../data/" + s["instance"]
            a, b = runs[key]["failed"], runs[key]["failed-full"]
            inst = wcnf.read(str(REPO / "data" / s["instance"]), s["format"])
            plain, eff, dec, max_len = degrees(inst)
            leaves = sum(int(b[k]) for k in TERMINAL)
            rows.append(dict(set=s["set"], instance=s["instance"], vars=inst.num_vars, max_len=max_len,
                             plain=plain, effective=eff, decisive=dec,
                             share=int(b["prunes_constraint"]) / max(1, leaves), outcome=outcome(a, b)))
    if len(sys.argv) > 2:
        with open(sys.argv[2], "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)

    sets = list(dict.fromkeys(r["set"] for r in rows))
    by = {s: [r for r in rows if r["set"] == s] for s in sets}
    sets.sort(key=lambda s: st.median(r["effective"] for r in by[s]))
    print("| set | instances | neighbors | effective | decisive | C(v) share of the leaves | full better / worse |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    for s in sets:
        g = by[s]
        print(f"| {s} | {len(g)} | {st.median(r['plain'] for r in g):.0f} | "
              f"{st.median(r['effective'] for r in g):.1f} | {st.median(r['decisive'] for r in g):.0f} | "
              f"{st.median(r['share'] for r in g):.1%} | "
              f"{sum(r['outcome'] > 0 for r in g)} / {sum(r['outcome'] < 0 for r in g)} |")

    for label, subset in (("all", rows), ("2-literal clauses only", [r for r in rows if r["max_len"] <= 2])):
        print(f"\n{label}: {len(subset)} instances")
        for key in ("plain", "effective", "decisive"):
            rho = spearmanr([r[key] for r in subset], [r["share"] for r in subset]).statistic
            better = [r[key] for r in subset if r["outcome"] > 0]
            worse = [r[key] for r in subset if r["outcome"] < 0]
            u = mannwhitneyu(worse, better).statistic
            auc = u / (len(better) * len(worse))
            print(f"  {key:9}: Spearman with the C(v) share {rho:+.2f}; "
                  f"P(a worse instance has the larger degree) = {auc:.2f} "
                  f"({len(better)} better, {len(worse)} worse)")


if __name__ == "__main__":
    main()
