#!/usr/bin/env python3
"""C18: several measured steps side by side, against MaxCDCL (solver/PLAN.md, C18, steps 7a to 7c).

    python3 tools/analysis/c18_compare.py 7 7a 7b 7c

Reads results/c18_step<N>.csv for each step named and MaxCDCL from results/maxcdcl_baseline.csv; prints, in markdown:
(a) on the instances MaxCDCL needs at least 1 s for and that MaxCDCL and every step solve, the instructions as a ratio
to MaxCDCL's by family (geometric mean; the cost per conflict in brackets); (b) per instance against the first step,
the instances 10% or more better and 10% or more worse; (c) the instances solved within 60 s; (d) on the instances
MaxCDCL solves in under 1 s, the median CPU seconds; and the optima that differ from MaxCDCL's.
"""
import csv, collections, math, sys
from pathlib import Path
R = Path(__file__).resolve().parents[2] / "results"
def load(s): return {r["instance"]: r for r in csv.DictReader(open(R / f"c18_step{s}.csv")) if r["group"] == "new"}
V = sys.argv[1:] or ["7", "7a", "7b", "7c"]
NAME = {v: f"step {v}" for v in V}
d = {v: load(v) for v in V}
st = {r["instance"]: r for r in csv.DictReader(open(R / "maxcdcl_baseline.csv")) if r["seed"] == "1"}
ok = lambda r: r is not None and r["status"] == "ok"
common = [k for k in d["7"] if ok(st.get(k)) and float(st[k]["user"]) >= 1 and all(ok(d[v].get(k)) for v in V)]
geo = lambda xs: math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")
fam = collections.defaultdict(list)
for k in common: fam[d["7"][k]["family"]].append(k)
print(f"(a) Instances MaxCDCL needs at least 1 s for, solved by MaxCDCL and by all four versions ({len(common)}): "
      "instructions as a ratio to MaxCDCL's (geometric mean); per conflict in brackets\n")
print("| family | instances | " + " | ".join(NAME[v] for v in V) + " |")
print("|---|---:|" + "---:|" * len(V))
def cell(ks, v):
    ins = geo([float(d[v][k]["instructions"]) / float(st[k]["instructions"]) for k in ks])
    pc = geo([(float(d[v][k]["instructions"]) / max(1, int(d[v][k]["conflicts"]))) /
              (float(st[k]["instructions"]) / max(1, int(st[k]["conflicts"]))) for k in ks])
    return f"{ins:.2f} ({pc:.2f})"
for f, ks in sorted(fam.items(), key=lambda x: -len(x[1])):
    print(f"| {f} | {len(ks)} | " + " | ".join(cell(ks, v) for v in V) + " |")
print(f"| all | {len(common)} | " + " | ".join(cell(common, v).split(' ')[0] for v in V) + " |\n")
print("(b) Against " + NAME[V[0]] + ", per instance (instructions), on the same set: 10% or more better / 10% or more worse\n")
print("| family | " + " | ".join(NAME[v] for v in V[1:]) + " |")
print("|---|" + "---|" * (len(V) - 1))
tot = {v: [0, 0] for v in V[1:]}
for f, ks in sorted(fam.items(), key=lambda x: -len(x[1])):
    cells = []
    for v in V[1:]:
        q = [float(d[v][k]["instructions"]) / float(d["7"][k]["instructions"]) for k in ks]
        b, w = sum(x <= 0.9 for x in q), sum(x >= 1.1 for x in q)
        tot[v][0] += b; tot[v][1] += w; cells.append(f"{b} / {w}")
    print(f"| {f} | " + " | ".join(cells) + " |")
print("| all | " + " | ".join(f"{tot[v][0]} / {tot[v][1]}" for v in V[1:]) + " |\n")
print("(c) Solved within 60 s (of 788; MaxCDCL " + str(sum(ok(st.get(k)) for k in d["7"])) + "): " +
      ", ".join(f"{NAME[v]} {sum(ok(r) for r in d[v].values())}" for v in V))
small = [k for k in d["7"] if ok(st.get(k)) and float(st[k]["user"]) < 1 and all(ok(d[v].get(k)) for v in V)]
sf = collections.defaultdict(list)
for k in small: sf[d["7"][k]["family"]].append(k)
print("\n(d) Instances MaxCDCL solves in under 1 s, solved by all: median CPU seconds\n")
print("| family | instances | MaxCDCL | " + " | ".join(NAME[v] for v in V) + " |")
print("|---|---:|---:|" + "---:|" * len(V))
med = lambda xs: sorted(xs)[len(xs) // 2]
for f, ks in sorted(sf.items(), key=lambda x: -len(x[1])):
    print(f"| {f} | {len(ks)} | {med([float(st[k]['user']) for k in ks]):.2f} | " +
          " | ".join(f"{med([float(d[v][k]['user']) for k in ks]):.2f}" for v in V) + " |")
wrong = [k for v in V[1:] for k, r in d[v].items() if ok(r) and ok(st.get(k)) and str(r["best"]) != str(st[k]["optimum"])]
bad = [(v, r["status"]) for v in V[1:] for r in d[v].values() if r["status"] not in ("ok", "timeout", "unsat")]
print(f"\noptima that differ from MaxCDCL's: {len(wrong)}; runs with another status: {len(bad)}")
