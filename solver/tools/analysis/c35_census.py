#!/usr/bin/env python3
"""C35 (21 Nov): a census of the MaxSAT Evaluations' exact tracks, 2019 to 2026, for the structure where MaxACDC's
constraints act. No downloads, no solver runs.

    python3 -I tools/analysis/c35_census.py [--csv results/c35_census.csv]

The user, 21 Nov: "Let us for now focus on discovering formulas where our solver leads to clear gains" (PLAN.md,
the direction of 21 Nov). The metadata of the MaxSAT Lib (data/mse/metadata/: meta.db gives each instance's family,
the tracks it was used in and its optimal and best known costs; base.db the numbers of hard and soft clauses of each
length) describes every instance of the exact (until 2022: complete) tracks, unweighted and weighted.

A constraint of Lemma 2.4' counts terms, and its terms come from soft clauses of two or more literals; with unit soft
clauses only, it shrinks to its preference form (the literal or an escape). Hard clauses give escapes, which weaken
it. So per family (and kind, unweighted or weighted):
  - long soft: the median share of soft clauses with two or more literals; binary soft: of exactly two;
  - soft / var, hard / var: the median numbers of soft and hard clauses per variable;
  - vars: the median number of variables;
  - open: the instances whose optimum the metadata does not know (no exact solver proved it);
  - weight ratio (weighted families): the median ratio of the largest soft weight to the smallest.
The families are sorted into four groups:
  A  the counting form, few hard clauses: long soft >= 0.5 and hard / var <= 1;
  B  the counting form, more hard clauses: long soft >= 0.5 and hard / var > 1;
  C  mixed: long soft from 0.1 to 0.5;
  D  the preference form only: long soft < 0.1.
"""
import argparse
import csv
import sqlite3
import statistics as st
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SOLVER = HERE.parents[1]
META = SOLVER.parent / "data" / "mse" / "metadata"


def track_ok(t):
    year, kind = t.split("-")[0], "-".join(t.split("-")[1:])
    return year.isdigit() and kind in ("complete-unweighted", "complete-weighted", "exact-unweighted", "exact-weighted")


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--csv", default=str(SOLVER / "results" / "c35_census.csv"))
    a = ap.parse_args(argv[1:])
    meta = sqlite3.connect(META / "meta.db")
    base = sqlite3.connect(META / "base.db")
    tracks = {}
    for h, t in meta.execute("select hash, value from used_in"):
        if track_ok(t):
            tracks.setdefault(h, set()).add(t)
    info = {h: (fam, opt) for h, fam, opt in meta.execute("select hash, family, optimal_cost from features")}
    cols = ["variables", "h_clauses", "s_clauses", "s_cls1", "s_cls2", "s_weight_min", "s_weight_max"]
    fams = {}
    for h, ts in tracks.items():
        r = base.execute(f"select {','.join(cols)} from features where hash=?", (h,)).fetchone()
        if not r or any(x in (None, "empty", "") for x in r[:5]):
            continue
        v, hc, sc, s1, s2 = (float(x) for x in r[:5])
        if v <= 0 or sc <= 0:
            continue
        try:
            wr = float(r[6]) / max(1.0, float(r[5]))
        except (TypeError, ValueError):
            wr = 1.0
        fam, opt = info.get(h, ("unknown", "unknown"))
        for kind in {t.rsplit("-", 1)[1] for t in ts}:
            years = sorted({int(t.split("-")[0]) for t in ts if t.endswith(kind)})
            fams.setdefault((fam, kind), []).append(dict(v=v, hpv=hc / v, spv=sc / v, long=(sc - s1) / sc,
                                                         bin=s2 / sc, open=opt == "unknown", wr=wr, years=years))
    rows = []
    for (fam, kind), xs in fams.items():
        long = st.median(x["long"] for x in xs)
        hpv = st.median(x["hpv"] for x in xs)
        group = ("A" if hpv <= 1 else "B") if long >= 0.5 else ("C" if long >= 0.1 else "D")
        years = sorted({y for x in xs for y in x["years"]})
        rows.append(dict(group=group, kind=kind, family=fam, instances=len(xs), open=sum(x["open"] for x in xs),
                         years=f"{years[0]}-{years[-1]}" if years else "", vars=int(st.median(x["v"] for x in xs)),
                         long_soft=round(long, 2), binary_soft=round(st.median(x["bin"] for x in xs), 2),
                         soft_per_var=round(st.median(x["spv"] for x in xs), 2), hard_per_var=round(hpv, 2),
                         weight_ratio=round(st.median(x["wr"] for x in xs), 1) if kind == "weighted" else 1.0))
    rows.sort(key=lambda r: (r["group"], r["kind"], r["vars"]))
    Path(a.csv).parent.mkdir(parents=True, exist_ok=True)
    with open(a.csv, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    names = {"A": "the counting form, few hard clauses", "B": "the counting form, more hard clauses",
             "C": "mixed", "D": "the preference form only"}
    print("| group | kind | families | instances | open |")
    print("|---|---|---:|---:|---:|")
    for g in "ABCD":
        for kind in ("unweighted", "weighted"):
            rs = [r for r in rows if r["group"] == g and r["kind"] == kind]
            print(f"| {g}: {names[g]} | {kind} | {len(rs)} | {sum(r['instances'] for r in rs)} | "
                  f"{sum(r['open'] for r in rs)} |")
    for g in "ABC":
        print(f"\ngroup {g}: {names[g]}")
        print("| kind | family | instances | open | years | vars | long soft | binary soft | soft / var | hard / var | "
              "weight ratio |")
        print("|---|---|---:|---:|---|---:|---:|---:|---:|---:|---:|")
        for r in rows:
            if r["group"] == g:
                print(f"| {r['kind']} | {r['family']} | {r['instances']} | {r['open']} | {r['years']} | {r['vars']:,} | "
                      f"{r['long_soft']} | {r['binary_soft']} | {r['soft_per_var']} | {r['hard_per_var']} | "
                      f"{r['weight_ratio']} |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
