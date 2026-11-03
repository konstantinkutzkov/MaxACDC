#!/usr/bin/env python3
"""Writes sets.csv, the list of the benchmark instances (T17).

  python3 -I manifest.py

One row per instance file: the set, the path relative to data/, the format
msolver needs (--format=maxcut for edge lists), the SHA-256 sum, and the known
optimum if there is one (field, value, source). The optima come from
optima_*.csv; the runner (solver/tools/run.py) reads sets.csv as its optima
file. Run fetch.sh and prepare.sh first.
"""

import csv
import glob
import hashlib
import os

HERE = os.path.dirname(os.path.abspath(__file__))
MSE = "mse/maxcut/maxsat_instances/master_set/unweighted/maxcut"

# The sets, as glob patterns relative to data/, with the input format.
SETS = [
    ("biqmac-rudy", ["biqmac/all/mac/rudy/*"], "maxcut"),
    ("biqmac-ising", ["biqmac/all/mac/ising/*"], "maxcut"),
    ("borchers-2sat", ["borchers/*varprobs/2satprobs/*.cnf"], "cnf"),
    ("borchers-3sat", ["borchers/*varprobs/3satprobs/*.cnf"], "cnf"),
    ("borchers-w2sat", ["borchers/wcnf/*varprobs/w2satprobs/*.wcnf"], "wcnf"),
    ("borchers-w3sat", ["borchers/wcnf/*varprobs/w3satprobs/*.wcnf"], "wcnf"),
    ("mse-maxcut-bipartite", [f"{MSE}/bipartite/*.wcnf"], "wcnf"),
    ("mse-maxcut-dimacs", [f"{MSE}/dimacs_mod/*.wcnf"], "wcnf"),
    ("mse-maxcut-random", [f"{MSE}/random/*.wcnf"], "wcnf"),
    ("mse-maxcut-spinglass", [f"{MSE}/spinGlass/*/*.wcnf"], "wcnf"),
    ("gen-gnp-d4", ["generated/gnp-d4/*"], "wcnf"),
    ("gen-gnp-d6", ["generated/gnp-d6/*"], "wcnf"),
    ("gen-gnp-d10", ["generated/gnp-d10/*"], "wcnf"),
    ("gen-gnp-d16", ["generated/gnp-d16/*"], "wcnf"),
    ("gen-paper-unbiased", ["generated/paper-unbiased/*"], "wcnf"),
    ("gen-paper-biased", ["generated/paper-biased/*"], "wcnf"),
    ("gen-paper-random_support", ["generated/paper-random_support/*"], "wcnf"),
    ("gen-maxcut-reg3", ["generated/maxcut-reg3/*"], "maxcut"),
    ("gen-maxcut-reg4", ["generated/maxcut-reg4/*"], "maxcut"),
    ("gen-maxcut-sbm", ["generated/maxcut-sbm/*"], "maxcut"),
]


def sha256(path: str) -> str:
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def main() -> None:
    optima = {}
    for name in sorted(glob.glob(os.path.join(HERE, "optima_*.csv"))):
        with open(name, newline="") as f:
            for row in csv.DictReader(f):
                optima[row["instance"]] = row
    rows = []
    for set_name, patterns, fmt in SETS:
        files = sorted({path for p in patterns for path in glob.glob(os.path.join(HERE, p)) if os.path.isfile(path)})
        if not files:
            raise SystemExit(f"{set_name}: no files; run fetch.sh and prepare.sh first")
        for path in files:
            instance = os.path.relpath(path, HERE)
            known = optima.pop(instance, {})
            rows.append({"set": set_name, "instance": instance, "format": fmt, "sha256": sha256(path),
                         "field": known.get("field", ""), "value": known.get("value", ""),
                         "source": known.get("source", "")})
    if optima:
        raise SystemExit(f"optima for files in no set: {sorted(optima)[:5]}")
    with open(os.path.join(HERE, "sets.csv"), "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["set", "instance", "format", "sha256", "field", "value", "source"])
        writer.writeheader()
        writer.writerows(rows)
    counts = {}
    for row in rows:
        counts.setdefault(row["set"], [0, 0])
        counts[row["set"]][0] += 1
        counts[row["set"]][1] += bool(row["value"])
    for set_name, (n, known) in counts.items():
        print(f"{set_name:26} {n:4} instances, {known:4} known optima")
    print(f"{len(rows)} instances in sets.csv")


if __name__ == "__main__":
    main()
