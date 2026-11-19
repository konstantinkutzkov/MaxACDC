#!/usr/bin/env python3
"""C20, steps 1 and 2: how often each constraint fires and what it costs, and what selection rules would keep
(solver/PLAN.md, C20). Run in solver/:

    python3 tools/analysis/c20_stats.py run --binary PATH [--seed 1] [--jobs 6] [--max-load 4]
    python3 tools/analysis/c20_stats.py report [--seed 1]

"run" runs the binary with -acdc-encode -acdc-use=<file> on the progress set (tools/analysis/c19_progress.py), 180 s
of CPU, and keeps each use file in results/raw/c20_stats/ (not committed); it writes one row per constraint to
results/c20_constraints.csv. The use file (core/AcdcUse.cc) has a K line per constraint (bound and weight after
dividing by the gcd of the weights) and a C line per clause of ours with its constraint's preferred literal (0: a
clause several constraints share) and its uses: ms (in a conflict analysis of the search), lk_forced (an original
literal forced in the lookahead), lk_core1 and lk_core2 (in the trace-back of a contradiction of the lookahead's
first or second phase), lk_cut (in a lookahead call that ended in a cut), lk_aux (an auxiliary literal forced in
the lookahead), ms_forced and ms_aux (the same in the search).

"report" prints, per instance, how the firings spread over the constraints by tightness (bound / weight), and what
rules with thresholds relative to the formula's size would keep: the share of the constraints, of the encoding
(clauses plus auxiliary variables), of the firings and of the cost. The counts come from runs with every
constraint, so the shares are estimates: a run with fewer constraints takes another path.
"""
import argparse
import csv
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_progress as P  # noqa: E402

D = P.D
RAW = D.RES / "raw" / "c20_stats"
CSV = D.RES / "c20_constraints.csv"
KINDS = ["ms", "lk_forced", "lk_core1", "lk_core2", "lk_cut", "lk_aux", "ms_forced", "ms_aux"]
FIELDS = ["instance", "family", "seed", "index", "pref", "bound", "terms", "weight", "form", "escapes", "clauses",
          "literals", "aux", "n", "hard", "soft"] + KINDS


def use_path(path, seed):
    return RAW / (P.name(path) + f".s{seed}.use")


def parse(use_file):
    """(header dict, {pref: constraint row}) of a use file; the clauses are summed by their constraint."""
    head, cons, by_pref = {}, {}, {}
    aux_first = None
    for line in open(use_file):
        t = line.split()
        if not t:
            continue
        if t[0] == "#" and len(t) > 2 and t[1] == "vars":
            head["n"] = int(t[2])
        elif t[0] == "#" and len(t) > 2 and t[1] == "formula":
            head.update(hard=int(t[3]), soft=int(t[5]), aux_first=int(t[7]), aux_total=int(t[9]))
            aux_first = int(t[7])
        elif t[0] in ("K", "N"):  # C33: N, a non-strict constraint of -acdc-nonstrict (pref is its literal, -l_v)
            k = dict(index=int(t[1]), pref=int(t[2]), bound=int(t[3]), terms=int(t[4]), weight=int(t[5]),
                     form=int(t[6]), escapes=int(t[7]), clauses=0, literals=0, auxset=set(), ns=t[0] == "N")
            k.update({kind: 0 for kind in KINDS})
            cons[k["index"]] = k
            by_pref[k["pref"]] = k
        elif t[0] == "C":
            left, right = line.split("|")
            f = left.split()
            pref = int(f[2])
            k = by_pref.get(pref)
            if k is None:  # a shared clause (pref 0)
                k = by_pref.setdefault(0, dict(index=-1, pref=0, bound=-2, terms=0, weight=0, form=-2, escapes=0,
                                               clauses=0, literals=0, auxset=set(), **{kind: 0 for kind in KINDS}))
            lits = [int(x) for x in right.split()]
            k["clauses"] += 1
            k["literals"] += len(lits)
            k["auxset"].update(abs(x) for x in lits if aux_first is not None and abs(x) >= aux_first)
            for kind, x in zip(KINDS, f[8:8 + len(KINDS)]):
                k[kind] += int(x)
    rows = sorted(by_pref.values(), key=lambda k: k["index"])
    for k in rows:
        k["aux"] = len(k.pop("auxset"))
    return head, rows


def do_run(a):
    RAW.mkdir(parents=True, exist_ok=True)
    P.wait_for_load(a.max_load)
    t0 = time.time()

    def task(item):
        fam, path, _ = item
        out = use_path(path, a.seed)
        subprocess.run([str(a.binary), "-acdc-encode", f"-acdc-use={out}", f"-rnd-seed={a.seed}",
                        f"-cpu-lim={P.LIMIT}", str(D.REPO / path)], capture_output=True, text=True)
        return fam, path

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for fam, path in ex.map(task, P.PROGRESS):
            print(f"  {P.name(path)} done, {time.time() - t0:.0f} s", flush=True)
    rows = []
    for fam, path, _ in P.PROGRESS:
        head, cons = parse(use_path(path, a.seed))
        for k in cons:
            rows.append(dict(k, instance=path, family=fam, seed=a.seed, n=head.get("n"), hard=head.get("hard"),
                             soft=head.get("soft")))
    with open(CSV, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} constraint rows in {CSV.relative_to(D.SOLVER)}")
    return 0


def tight(k):
    return 0.0 if k["bound"] < 0 or k["weight"] <= 0 else k["bound"] / k["weight"]


def size(k):
    return k["clauses"] + k["aux"]


def fires(k):
    return k["lk_forced"] + k["ms_forced"]


def core(k):
    return k["lk_core1"] + k["lk_core2"]


def cost(k):
    return k["lk_aux"] + k["ms_aux"]


def pct(x, y):
    return f"{100 * x / y:.0f}%" if y else "-"


def keep_table(cons, formula, rules):
    tot = dict(n=len(cons), size=sum(map(size, cons)), fires=sum(map(fires, cons)), core=sum(map(core, cons)),
               ms=sum(k["ms"] for k in cons), cost=sum(map(cost, cons)))
    print("| rule | constraints | encoding | firings (forced literals) | in lookahead contradictions | in search "
          "conflicts | cost (auxiliary assignments) |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    print(f"| all | {tot['n']} | {tot['size']} | {tot['fires']} | {tot['core']} | {tot['ms']} | {tot['cost']} |")
    for name, kept in rules:
        print(f"| {name} | {pct(len(kept), tot['n'])} | {pct(sum(map(size, kept)), tot['size'])} | "
              f"{pct(sum(map(fires, kept)), tot['fires'])} | {pct(sum(map(core, kept)), tot['core'])} | "
              f"{pct(sum(k['ms'] for k in kept), tot['ms'])} | {pct(sum(map(cost, kept)), tot['cost'])} |")


def do_report(a):
    for fam, path, _ in P.PROGRESS:
        up = use_path(path, a.seed)
        if not up.exists():
            continue
        head, rows = parse(up)
        cons = [k for k in rows if k["index"] >= 0]
        shared = [k for k in rows if k["index"] < 0]
        n, F = head.get("n", 0), head.get("hard", 0) + head.get("soft", 0)
        print(f"\n### {P.name(path)} ({fam}): {n} variables, {head.get('hard')} hard and {head.get('soft')} soft "
              f"clauses; {len(cons)} constraints, {sum(map(size, cons))} clauses and auxiliary variables"
              + (f" (+{sum(map(size, shared))} shared)" if shared else "") + "\n")
        bins = [(0, 0.0), (0.0, 0.2), (0.2, 0.35), (0.35, 0.5), (0.5, 1.01)]
        print("| tightness (bound / weight) | constraints | firing at all | firings | in lookahead contradictions | "
              "encoding | cost |")
        print("|---|---:|---:|---:|---:|---:|---:|")
        for lo, hi in bins:
            ks = [k for k in cons if (tight(k) == 0 if hi == 0.0 else lo < tight(k) <= hi)]
            if not ks:
                continue
            label = "one clause or bound 0" if hi == 0.0 else f"({lo}, {min(hi, 1.0)}]"
            print(f"| {label} | {len(ks)} | {sum(1 for k in ks if fires(k) or core(k))} | {sum(map(fires, ks))} | "
                  f"{sum(map(core, ks))} | {sum(map(size, ks))} | {sum(map(cost, ks))} |")
        per_var = F / n if n else 0
        rules = []
        for tau in (0.2, 0.35, 0.5):
            rules.append((f"tightness ≤ {tau}", [k for k in cons if tight(k) <= tau]))
        for alpha in (1, 3, 10):
            rules.append((f"encoding per constraint ≤ {alpha} × clauses per variable ({alpha * per_var:.0f})",
                          [k for k in cons if size(k) <= alpha * per_var]))
        for kb in (0.5, 1, 2):
            kept, used = [], 0
            for k in sorted(cons, key=lambda k: (size(k), tight(k))):
                if used + size(k) > kb * F:
                    break
                kept.append(k)
                used += size(k)
            rules.append((f"budget {kb} × the formula ({kb * F:.0f}), smallest first", kept))
        print()
        keep_table(cons, F, rules)
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--binary", required=True)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p = sub.add_parser("report")
    p.add_argument("--seed", type=int, default=1)
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
