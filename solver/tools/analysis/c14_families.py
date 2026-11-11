#!/usr/bin/env python3
"""C14 step 2: how large are the families of the constraints in our datasets?

  python3 tools/analysis/c14_families.py [--sets NAME,NAME] [--limit N] [--jobs 4] [--tmp DIR] [--out CSV]
  python3 tools/analysis/c14_families.py --table [CSV]

The first form counts, the second prints Markdown tables from the CSV.

For every instance of ../data/sets.csv, the fork runs with -acdc-fixed -acdc-dump
on a WCNF copy and prints, at the start, the constraint of every variable or why
it has none. The search is not needed after that: the run is stopped after 2 s
and repeated with 10 s and 60 s if a variable's line is missing. The fork
handles unweighted instances only, so a weighted instance (a soft clause with a
weight other than 1) is recorded and not run.

The family of C(l_v) is the set of clauses (l_v v -t1 v ... v -tk), one for
every minimal set {t1, ..., tk} of terms whose weight exceeds the bound (C14,
PLAN.md). It is counted exactly. With the terms sorted by weight, descending, a
minimal set is a set R of heavier terms with w(R) <= bound plus one lighter
term that lifts the weight over the bound; a knapsack count over the sums up to
the bound gives the number of sets and their total length. Python integers, since
the families of dense instances reach 10^90. The count agrees with the fork's
own family_clauses (-acdc-clauses) on the instances of C14 step 1.

For each instance the CSV has: the variables by status; the usable constraints;
the terms per constraint (median, maximum) and the bound (median); the clauses
of the families (total, median and maximum per constraint) and their average
length; the constraints per literal (the cost of a counter update): the mean
over all literals and the maximum; and for N = 10, ..., 100000 the constraints
whose family has at most N clauses and the clauses that -acdc-clauses=N would
write.
"""

from __future__ import annotations

import argparse
import csv
import math
import statistics
import sys
import tempfile
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOLVER / "tools"))
sys.path.insert(0, str(SOLVER / "tools" / "analysis"))

from c04_recompute import parse_dump, run_fork  # noqa: E402
from wcnf import read, write_wcnf  # noqa: E402

DATA = SOLVER.parent / "data"
DEFAULT_CSV = SOLVER / "results" / "c14_families.csv"
THRESHOLDS = (10, 100, 1000, 10000, 100000)
TIMEOUTS = (2, 10, 60)
FIELDS = (["set", "instance", "kind", "n", "soft", "hard", "soft_len_max", "ran", "timeout_s",
           "constraints", "skip_hard", "skip_long", "skip_fixed", "skip_never", "skip_negative", "gone",
           "terms_median", "terms_max", "bound_median", "family_total", "family_log10",
           "family_median", "family_max", "avg_len", "occ_mean", "occ_max"]
          + [f"n_le_{N}" for N in THRESHOLDS] + [f"clauses_le_{N}" for N in THRESHOLDS])


def family(weights: list[int], bound: int) -> tuple[int, int]:
    """(clauses, literals) of the family of a constraint with these term weights
    and this bound: one clause l_v v -t1 ... -tk per minimal set of terms with
    weight above the bound."""
    count = [0] * (bound + 1)  # subsets of the earlier (heavier) terms, by weight <= bound
    size = [0] * (bound + 1)   # and the sum of their cardinalities
    count[0] = 1
    clauses = literals = 0
    for w in sorted(weights, reverse=True):
        lo = max(0, bound - w + 1)  # the sets R that this term, the lightest, lifts over the bound
        c = sum(count[lo:])
        clauses += c
        literals += sum(size[lo:]) + 2 * c  # |R| terms, the lightest term, and l_v
        for t in range(bound, w - 1, -1):
            count[t] += count[t - w]
            size[t] += size[t - w] + count[t - w]
    return clauses, literals


def analyse(dump_lines: list[str], n: int) -> dict:
    _, gone, res = parse_dump(dump_lines)
    status = Counter()
    fams = []  # (clauses, literals, terms, bound)
    occ = Counter()
    for v, (st, _, bound, terms) in res.items():
        if v in gone or (terms and any(abs(l) in gone for l in terms)):
            status["gone"] += 1  # the fork never checks it (pcGone)
        elif st != "constraint":
            status[st] += 1
        else:
            status["constraint"] += 1
            c, lits = family(list(terms.values()), bound)
            fams.append((c, lits, len(terms), bound))
            for l in terms:
                occ[l] += 1
    sizes = sorted(f[0] for f in fams)
    total = sum(sizes)
    out = {"constraints": len(fams), "skip_hard": status["hard"], "skip_long": status["long"],
           "skip_fixed": status["fixed"], "skip_never": status["never"],
           "skip_negative": status["negative"], "gone": status["gone"]}
    if fams:
        out.update(terms_median=statistics.median(f[2] for f in fams), terms_max=max(f[2] for f in fams),
                   bound_median=statistics.median(f[3] for f in fams), family_total=total,
                   family_log10=round(math.log10(total), 2) if total else "",
                   family_median=sizes[len(sizes) // 2], family_max=sizes[-1],
                   avg_len=round(sum(f[1] for f in fams) / total, 2) if total else "",
                   occ_mean=round(sum(f[2] for f in fams) / (2 * n), 2), occ_max=max(occ.values()))
    for N in THRESHOLDS:
        small = [s for s in sizes if s <= N]
        out[f"n_le_{N}"] = len(small)
        out[f"clauses_le_{N}"] = sum(small)
    return out


def count_instance(job) -> dict:
    set_name, rel, fmt, tmp = job
    path = DATA / rel
    row = {"set": set_name, "instance": rel}
    if not path.exists():
        return {**row, "ran": "missing"}
    inst = read(str(path), fmt)
    used = max((abs(l) for lits in inst.hard for l in lits), default=0)
    used = max([used] + [abs(l) for _, lits in inst.soft for l in lits])
    row.update(kind="weighted" if any(w != 1 for w, _ in inst.soft) else "unweighted", n=used,
               soft=len(inst.soft), hard=len(inst.hard),
               soft_len_max=max((len(lits) for _, lits in inst.soft), default=0))
    if row["kind"] == "weighted":
        return {**row, "ran": "weighted"}
    wcnf = tmp / (rel.replace("/", "__") + ".wcnf")  # the file names repeat across the folders of a set
    with open(wcnf, "w") as f:
        write_wcnf(inst, f)
    for t in TIMEOUTS:
        lines = run_fork(wcnf, t)
        seen = {int(l.split()[3]) for l in lines if l.split()[2] == "var"}
        if len(seen) >= used:
            break
    else:
        return {**row, "ran": "incomplete", "timeout_s": TIMEOUTS[-1]}
    wcnf.unlink()
    return {**row, "ran": "dump", "timeout_s": t, **analyse(lines, used)}


def safe_count(job) -> dict:
    """count_instance, with a failure recorded in the row instead of ending the run."""
    try:
        return count_instance(job)
    except Exception as e:  # noqa: BLE001
        return {"set": job[0], "instance": job[1], "ran": f"error: {e!r}"[:120]}


def fmt(x) -> str:
    x = int(x)
    if x < 10**7:
        return f"{x:,}"
    return f"{float(x):.2e}" if x < 10**300 else f"10^{math.log10(x):.0f}"


def table(path: Path) -> None:
    rows = list(csv.DictReader(open(path)))
    by_set = defaultdict(list)
    for r in rows:
        by_set[r["set"]].append(r)

    print("**Clauses in the families of one instance** (sum over its constraints; instances with a constraint)\n")
    print("| set | instances | weighted, not run | without a constraint | with constraints | smallest | median | largest |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    for s, rs in by_set.items():
        weighted = sum(r["ran"] == "weighted" for r in rs)
        dumped = [r for r in rs if r["ran"] == "dump"]
        with_c = sorted(int(r["family_total"]) for r in dumped if int(r["constraints"]) > 0)
        other = len(rs) - weighted - len(dumped)
        none = len(dumped) - len(with_c)
        cells = [fmt(with_c[0]), fmt(with_c[len(with_c) // 2]), fmt(with_c[-1])] if with_c else ["–"] * 3
        extra = f" (+{other} not counted)" if other else ""
        print(f"| {s} | {len(rs)}{extra} | {weighted} | {none} | {len(with_c)} | " + " | ".join(cells) + " |")

    print("\n**Constraints with a small family** (share of all constraints of the set's counted instances)\n")
    print("| set | constraints | " + " | ".join(f"≤ {N:,} clauses" for N in THRESHOLDS) + " |")
    print("|---|---:|" + "---:|" * len(THRESHOLDS))
    for s, rs in by_set.items():
        dumped = [r for r in rs if r["ran"] == "dump" and int(r["constraints"]) > 0]
        total = sum(int(r["constraints"]) for r in dumped)
        if not total:
            continue
        shares = [sum(int(r[f"n_le_{N}"]) for r in dumped) / total for N in THRESHOLDS]
        print(f"| {s} | {total:,} | " + " | ".join(f"{100 * x:.0f}%" for x in shares) + " |")

    print("\n**What one set literal costs** (medians over the set's counted instances)\n")
    print("| set | terms per constraint | counter: constraints per literal | clauses: families per variable (the average watchers per literal) |")
    print("|---|---:|---:|---:|")
    for s, rs in by_set.items():
        dumped = [r for r in rs if r["ran"] == "dump" and int(r["constraints"]) > 0]
        if not dumped:
            continue
        tm = [float(r["terms_median"]) for r in dumped]
        om = [float(r["occ_mean"]) for r in dumped]
        cv = sorted(int(r["family_total"]) / int(r["n"]) for r in dumped)
        print(f"| {s} | {statistics.median(tm):g} | {statistics.median(om):.1f} | {fmt(statistics.median(cv))} |")

    print("\n**Instances that mix small and large families** (counted instances with some constraints of at most N clauses and some above)\n")
    print("| set | instances | N = 100 | N = 1,000 | N = 10,000 |")
    print("|---|---:|---:|---:|---:|")
    for s, rs in by_set.items():
        dumped = [r for r in rs if r["ran"] == "dump" and int(r["constraints"]) > 0]
        if not dumped:
            continue
        mixed = [sum(0 < int(r[f"n_le_{N}"]) < int(r["constraints"]) for r in dumped) for N in (100, 1000, 10000)]
        print(f"| {s} | {len(dumped)} | " + " | ".join(str(m) for m in mixed) + " |")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--table", nargs="?", const=str(DEFAULT_CSV), metavar="CSV", help="print the tables from a CSV")
    ap.add_argument("--sets", help="comma-separated set names (default: all)")
    ap.add_argument("--limit", type=int, help="at most this many instances per set")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--tmp", type=Path, help="folder for the WCNF copies (default: a temporary folder)")
    ap.add_argument("--out", type=Path, default=DEFAULT_CSV)
    args = ap.parse_args()
    if args.table:
        table(Path(args.table))
        return
    wanted = set(args.sets.split(",")) if args.sets else None
    per_set = Counter()
    todo = []
    for r in csv.DictReader(open(DATA / "sets.csv")):
        if wanted and r["set"] not in wanted:
            continue
        per_set[r["set"]] += 1
        if args.limit and per_set[r["set"]] > args.limit:
            continue
        todo.append((r["set"], r["instance"], r["format"]))
    with tempfile.TemporaryDirectory(dir=args.tmp) as tmp:
        jobs = [(s, i, f, Path(tmp)) for s, i, f in todo]
        rows = []
        with ThreadPoolExecutor(args.jobs) as pool:
            for k, row in enumerate(pool.map(safe_count, jobs), 1):
                rows.append(row)
                print(f"{k}/{len(jobs)} {row['set']} {row['instance']} {row['ran']}"
                      + (f" constraints {row.get('constraints')} family {row.get('family_total')}"
                         if row["ran"] == "dump" else ""), file=sys.stderr, flush=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with open(args.out, "w", newline="") as f:
        w = csv.DictWriter(f, FIELDS, restval="")
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} instances written to {args.out}", file=sys.stderr)


if __name__ == "__main__":
    main()
