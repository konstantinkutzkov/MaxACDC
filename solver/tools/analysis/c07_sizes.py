#!/usr/bin/env python3
"""C07 (20 Nov): the size of the weighted single-flip constraints on Biq Mac's Ising set, without runs.

    python3 -I tools/analysis/c07_sizes.py [data/biqmac/all/mac/ising]

The user, 20 Nov: "Yes, un-park C07 and write the design" (`notes/c07_design.md`, section 3).

Each file is a Max-Cut instance: a first line "n m", then m lines "u v J" with integer couplings J. In the MaxSAT
encoding an edge gives two soft clauses of weight |J|, so the flip of a vertex v changes the cost by
2 * (weight of the neighbours that favour the flip) - W_v, with W_v the sum of |J| over v's edges. Each vertex has two
constraints, as in MaxACDC (notes/c33_design.md, section 2, with weights):
  - C, the strict one, on the non-preferred value: the flip to the preferred value must lose, so the neighbours
    that favour it weigh at most ceil(W_v / 2) - 1;
  - C', the non-strict one, on the preferred value: the flip must not gain, so the neighbours that favour it weigh at
    most floor(W_v / 2).
On Max-Cut the terms of both are the neighbours with weights |J|. The plain form writes one clause per minimal set of
terms that weighs more than the bound. A vertex with more than MAXD neighbours keeps its MAXD heaviest terms with the
same bound: a weaker constraint, still exact (the dropped terms only add weight).

Prints per group of instances: the plain form's clauses against the formula's soft clauses (2 per edge), and the share
of constraints whose smallest violating set has 1, 2, or 3 or more terms (how many neighbours must be set before the
constraint acts).
"""
import collections
import itertools
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
MAXD = 12


def minimal_sets(ws, b):
    """The sizes of the minimal sets of indices whose weights sum to more than b."""
    out = []
    for k in range(1, len(ws) + 1):
        for s in itertools.combinations(range(len(ws)), k):
            t = sum(ws[i] for i in s)
            if t > b and all(t - ws[j] <= b for j in s):
                out.append(k)
    return out


def main(argv):
    d = Path(argv[1]) if len(argv) > 1 else REPO / "data" / "biqmac" / "all" / "mac" / "ising"
    groups = collections.defaultdict(lambda: dict(files=0, n=0, clauses=0, soft=0, smallest=collections.Counter(),
                                                  cut=0))
    for path in sorted(d.iterdir()):
        lines = path.read_text().split("\n")
        n, m = map(int, lines[0].split())
        adj = collections.defaultdict(list)
        for ln in lines[1:1 + m]:
            u, v, w = map(int, ln.split())
            if u != v and w != 0:  # as tools/wcnf.py reads Max-Cut: zero couplings and loops give no clause
                adj[u].append(abs(w))
                adj[v].append(abs(w))
        g = groups[re.sub(r"_\d+$", "", path.name)]
        g["files"] += 1
        g["n"] = n
        g["soft"] += 2 * sum(1 for ln in lines[1:1 + m] if int(ln.split()[2]) != 0 and ln.split()[0] != ln.split()[1])
        for v in range(1, n + 1):
            ws = sorted(adj[v], reverse=True)
            total = sum(ws)
            if len(ws) > MAXD:
                g["cut"] += 1
            for b in (-(-total // 2) - 1, total // 2):  # C, then C'
                sizes = minimal_sets(ws[:MAXD], b)
                g["clauses"] += len(sizes)
                g["smallest"][min(sizes)] += 1
    print("| group | files | vertices | plain-form clauses / soft clauses | smallest violating set: 1 / 2 / 3+ terms |")
    print("|---|---:|---:|---:|---|")
    for name, g in groups.items():
        s = g["smallest"]
        tot = sum(s.values())
        rest = tot - s[1] - s[2]
        note = f" (the {MAXD} heaviest terms)" if g["cut"] else ""
        print(f"| `{name}` | {g['files']} | {g['n']} | {g['clauses'] / g['soft']:.2f}{note} | "
              f"{100 * s[1] / tot:.0f}% / {100 * s[2] / tot:.0f}% / {100 * rest / tot:.0f}% |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
