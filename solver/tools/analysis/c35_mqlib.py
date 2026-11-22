#!/usr/bin/env python3
"""C35 (20 Nov): MQLib's index searched for known Max-Cut instances in the class where MaxACDC's constraints help.

    python3 -I tools/analysis/c35_mqlib.py [data/mqlib/index]

The user, 20 Nov: "Let us try to find some *already known* instances where MaxACDC would work"; then "Yes, download
the two index files" (data/fetch.sh: MQLib's data/instance_header_info.csv and data/metrics.csv; no instance files).

MaxACDC runs unweighted formulas, which on Max-Cut means unit or +-1 edge weights. The constraints help most on sparse
regular graphs with few neighbours per vertex (4-regular graphs, 6-regular 3D spin glasses). metrics.csv holds
normalized values: the weights divided by the largest |w|, the degrees divided by n - 1. All |w| are equal when
weight_stdev^2 + weight_mean^2 is 1.

Prints: the weight types; the instances with unit or +-1 weights, 50 to 3,000 nodes and at most 8 neighbours per
vertex on average; and the 3D spin glasses and tori of every size.
"""
import collections
import csv
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]


def weight_type(m):
    lo, hi, mean, sd = (float(m[k]) for k in ("weight_min", "weight_max", "weight_mean", "weight_stdev"))
    equal = abs(sd * sd + mean * mean - 1) < 1e-3
    if lo == hi == 1:
        return "unit"
    return "+-1" if equal and lo == -1 and hi == 1 else "other"


def main(argv):
    d = Path(argv[1]) if len(argv) > 1 else REPO / "data" / "mqlib" / "index"
    head = {r["fname"]: r for r in csv.DictReader(open(d / "instance_header_info.csv", newline=""))}
    met = {r["graphname"]: r for r in csv.DictReader(open(d / "metrics.csv", newline=""))}
    rows = []
    for name, h in head.items():
        n, e = int(h["n"]), int(h["m"])
        m = met[name]
        rows.append(dict(name=name, n=n, m=e, deg=2 * e / n, w=weight_type(m), pos=float(m["percent_pos"]),
                         dmin=round(float(m["deg_min"]) * (n - 1)), dmax=round(float(m["deg_max"]) * (n - 1)),
                         note=" ".join(h["comments"].split())[:100]))
    print(f"{len(rows)} instances; weight types {dict(collections.Counter(r['w'] for r in rows))}")
    print("\nunit or +-1 weights, 50 to 3,000 nodes, at most 8 neighbours per vertex on average:")
    for r in sorted(rows, key=lambda r: (r["n"], r["name"])):
        if r["w"] != "other" and 50 <= r["n"] <= 3000 and r["deg"] <= 8:
            print(f"  {r['name']:16s} n {r['n']:5d} m {r['m']:6d} neighbours {r['deg']:5.2f} ({r['dmin']} to {r['dmax']}) "
                  f"{r['w']:5s} | {r['note']}")
    print("\n3D spin glasses (Festa et al. 2002) and DIMACS tori, every size:")
    for r in sorted(rows, key=lambda r: (r["n"], r["name"])):
        if "festa" in r["note"].lower() or "dimacs 7" in r["note"].lower():
            print(f"  {r['name']:16s} n {r['n']:5d} m {r['m']:6d} {r['w']:5s} positive {r['pos']:.4f} | {r['note'][:60]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
