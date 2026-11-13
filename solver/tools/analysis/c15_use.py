#!/usr/bin/env python3
"""C15, step 1: the use of the complete family as clauses (solver/PLAN.md, C15, step 1).

    python3 tools/analysis/c15_use.py run [--seeds 10] [--jobs 4]
    python3 tools/analysis/c15_use.py report

`run` writes every constraint's family as clauses (-acdc-fixed -acdc-rename-map -acdc-clauses=1000000) on p2500 and
pm1s_80.1 and counts, with -acdc-use, how often each family clause is used (solver/maxacdc/FORK.md, -acdc-use). Each
seed also runs without the switch: the counters only read, so the search must be identical. Raw files go to
results/raw/c15_use/ (not committed), one row per run to results/c15_use.csv.

The uses of a clause (columns of the use file):
    ms         in a conflict analysis of the main search (the conflict clause or a resolved reason)
    lk_forced  forced a literal in the lookahead
    lk_core1   read in the trace-back of a contradiction of the lookahead's first phase
    lk_core2   the same in the second phase
    lk_cut     in a contradiction of a lookahead call that ended in a conflict (a UB-cut), once per call
"""
import argparse
import csv
import math
import os
import re
import statistics as st
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
REPO = SOLVER.parent
BINARY = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"
RAW = SOLVER / "results" / "raw" / "c15_use"
CSV = SOLVER / "results" / "c15_use.csv"
INSTANCES = {
    "p2500": "data/converted/data/borchers/100varprobs/2satprobs/p2500.cnf.wcnf",
    "pm1s_80.1": "data/converted/data/biqmac/all/mac/rudy/pm1s_80.1.wcnf",
}
SWITCHES = ["-acdc-fixed", "-acdc-rename-map", "-acdc-clauses=1000000"]
KINDS = ["ms", "lk_forced", "lk_core1", "lk_core2", "lk_cut"]


# ----------------------------------------------------------------------------------------------------------- running
def search_key(out):
    k = []
    for name in ("conflicts", "decisions", "propagations"):
        m = re.search(r"^c %s\s*:\s*(\d+)" % name, out, re.M)
        k.append(int(m.group(1)) if m else None)
    o = re.findall(r"^o (\d+)", out, re.M)
    k.append(int(o[-1]) if o else None)
    return k


def one_run(inst, seed):
    RAW.mkdir(parents=True, exist_ok=True)
    path = str(REPO / INSTANCES[inst])
    base = [str(BINARY), f"-rnd-seed={seed}"] + SWITCHES
    usef = RAW / f"{inst}_s{seed}.use"
    on = subprocess.run(["/usr/bin/time", "-l"] + base + [f"-acdc-use={usef}", path], capture_output=True, text=True)
    off = subprocess.run(base + [path], capture_output=True, text=True)
    (RAW / f"{inst}_s{seed}.out").write_text(on.stdout + on.stderr)
    (RAW / f"{inst}_s{seed}.off.out").write_text(off.stdout + off.stderr)
    kon, koff = search_key(on.stdout), search_key(off.stdout)
    status = "ok" if on.returncode == 30 and "s OPTIMUM FOUND" in on.stdout else f"exit{on.returncode}"
    ins = re.search(r"(\d+)\s+instructions retired", on.stderr)
    return {"instance": inst, "seed": seed, "status": status, "same_search": int(kon == koff and off.returncode == on.returncode),
            "conflicts": kon[0], "optimum": kon[3], "instructions_with_counters": ins.group(1) if ins else ""}


def do_run(a):
    jobs = [(i, s) for i in INSTANCES for s in range(1, a.seeds + 1)]
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        rows = list(ex.map(lambda j: one_run(*j), jobs))
    for r in rows:
        r.update(summarize(read_use(RAW / f"{r['instance']}_s{r['seed']}.use")))
    with open(CSV, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    bad = [r for r in rows if r["status"] != "ok" or not r["same_search"]]
    print(f"{len(rows)} runs, {len(bad)} not ok or not identical without the counters; {CSV}")
    return 1 if bad else 0


# ---------------------------------------------------------------------------------------------------------- reading
def read_use(path):
    clauses, lit_true, head = [], {}, {}
    for line in open(path):
        if line.startswith("# vars"):
            t = line.split()
            head = {t[i]: int(t[i + 1]) for i in range(1, len(t) - 1, 2)}
        elif line.startswith("C "):
            left, right = line.split("|")
            t = left.split()
            clauses.append({"id": int(t[1]), "pref": int(t[2]), "bound": int(t[3]), "terms": int(t[4]),
                            "root_size": int(t[5]), "end_size": int(t[6]), "removed": t[7],
                            "cnt": dict(zip(KINDS, map(int, t[8:13]))), "lits": list(map(int, right.split()))})
        elif line.startswith("L "):
            t = line.split()
            lit_true[int(t[1])] = int(t[2])
    return {"head": head, "clauses": clauses, "lit_true": lit_true}


def occurrences(inst):
    occ = {}
    for line in open(REPO / INSTANCES[inst]):
        t = line.split()
        if not t or t[0] in ("c", "p"):
            continue
        for x in map(int, t[1:-1]):
            occ[x] = occ.get(x, 0) + 1
    return occ


# --------------------------------------------------------------------------------------------------------- measuring
def useful(c):  # the uses that end in something: the lookahead's contradictions and the main search's analyses
    return c["cnt"]["lk_core1"] + c["cnt"]["lk_core2"] + c["cnt"]["ms"]


def top_share(values, frac):
    v = sorted(values, reverse=True)
    tot = sum(v)
    if tot == 0:
        return float("nan")
    k = max(1, math.ceil(frac * len(v)))
    return sum(v[:k]) / tot


def clauses_for(values, share):  # the fewest clauses that carry this share of the uses, as a fraction of all
    v = sorted(values, reverse=True)
    tot, acc = sum(v), 0
    for i, x in enumerate(v):
        acc += x
        if acc >= share * tot:
            return (i + 1) / len(v)
    return 1.0


def summarize(u):
    cl = u["clauses"]
    alive = [c for c in cl if c["root_size"] > 0]
    out = {"written": len(cl), "alive_at_search": len(alive)}
    for k in KINDS:
        vals = [c["cnt"][k] for c in alive]
        out[f"{k}_total"] = sum(vals)
        out[f"{k}_clauses_used"] = sum(1 for x in vals if x > 0)
    vals = [useful(c) for c in alive]
    out["useful_used"] = sum(1 for x in vals if x > 0)
    out["useful_top1"] = round(top_share(vals, 0.01), 4)
    out["useful_top10"] = round(top_share(vals, 0.10), 4)
    out["useful_for50"] = round(clauses_for(vals, 0.5), 4)
    out["useful_for90"] = round(clauses_for(vals, 0.9), 4)
    return out


def spearman(x, y):
    def ranks(v):
        order = sorted(range(len(v)), key=lambda i: v[i])
        r = [0.0] * len(v)
        i = 0
        while i < len(v):
            j = i
            while j + 1 < len(v) and v[order[j + 1]] == v[order[i]]:
                j += 1
            for k in range(i, j + 1):
                r[order[k]] = (i + j) / 2
            i = j + 1
        return r
    rx, ry = ranks(x), ranks(y)
    mx, my = st.mean(rx), st.mean(ry)
    num = sum((a - mx) * (b - my) for a, b in zip(rx, ry))
    den = math.sqrt(sum((a - mx) ** 2 for a in rx) * sum((b - my) ** 2 for b in ry))
    return num / den if den else float("nan")


def term_cover(u, half=0.5, min_uses=10):
    """Per constraint: keep its likeliest terms (the half with the most uses) and the clauses over them only. Returns,
    over the constraints with at least min_uses uses, the medians of (share of the uses kept, share of the family's
    clauses kept)."""
    by = {}
    for c in u["clauses"]:
        if c["root_size"] > 0:
            by.setdefault(c["pref"], []).append(c)
    kept_uses, kept_clauses = [], []
    for pref, cs in by.items():
        tot = sum(useful(c) for c in cs)
        if tot < min_uses:
            continue
        tu = {}
        for c in cs:
            for lit in c["lits"][1:]:
                tu[-lit] = tu.get(-lit, 0) + useful(c)
        terms = sorted(tu, key=lambda t: -tu[t])
        keep = set(terms[:max(1, math.ceil(half * len(terms)))])
        sel = [c for c in cs if all(-lit in keep for lit in c["lits"][1:])]
        kept_uses.append(sum(useful(c) for c in sel) / tot)
        kept_clauses.append(len(sel) / len(cs))
    if not kept_uses:
        return float("nan"), float("nan"), 0
    return st.median(kept_uses), st.median(kept_clauses), len(kept_uses)


def predictors(u, occ):
    conf = u["head"].get("conflicts", 0) or 1
    alive = [c for c in u["clauses"] if c["root_size"] > 0]
    y = [useful(c) for c in alive]
    length = [len(c["lits"]) for c in alive]
    gap = [occ.get(c["pref"], 0) - occ.get(-c["pref"], 0) for c in alive]
    def p_true(t):
        return u["lit_true"].get(t, 0) / conf
    mint = [min(p_true(-lit) for lit in c["lits"][1:]) for c in alive]
    logp = [sum(math.log(max(p_true(-lit), 1e-6)) for lit in c["lits"][1:]) for c in alive]
    return {"length": spearman(length, y), "gap": spearman(gap, y), "min term true": spearman(mint, y),
            "all terms true (product)": spearman(logp, y)}


def stability(uses):
    """uses: per seed, the useful uses of each written clause (aligned by number). The median over pairs of seeds of
    the share of one seed's top 10% that is in the other's top 10%, and the median rank correlation."""
    tops = []
    for v in uses:
        k = max(1, math.ceil(0.1 * sum(1 for x in v if x > 0)))
        tops.append(set(sorted(range(len(v)), key=lambda i: -v[i])[:k]))
    ov, rc = [], []
    for i in range(len(uses)):
        for j in range(i + 1, len(uses)):
            ov.append(len(tops[i] & tops[j]) / len(tops[i]))
            rc.append(spearman(uses[i], uses[j]))
    return st.median(ov), st.median(rc)


def do_report(a):
    rows = list(csv.DictReader(open(CSV)))
    print(f"{len(rows)} runs; identical search without the counters in {sum(int(r['same_search']) for r in rows)}; "
          f"solved {sum(r['status'] == 'ok' for r in rows)}\n")
    for inst in INSTANCES:
        rr = [r for r in rows if r["instance"] == inst]
        if not rr:
            continue
        files = sorted(RAW.glob(f"{inst}_s*.use"), key=lambda p: int(p.stem.split("_s")[-1]))
        us = [read_use(f) for f in files]
        same_family = all(x["clauses"] and [c["lits"] for c in x["clauses"]] == [c["lits"] for c in us[0]["clauses"]]
                          for x in us)
        med = lambda key: st.median(float(r[key]) for r in rr)
        print(f"== {inst}: {len(rr)} seeds; family written {int(med('written'))} clauses, alive when the search "
              f"starts {int(med('alive_at_search'))} (median); the same family in every seed: {same_family}")
        print("   clauses ever used (median over the seeds), of those alive at the start:")
        for k in KINDS:
            print(f"     {k:10s} {int(med(k + '_clauses_used')):>6}   uses {int(med(k + '_total')):>9}")
        print(f"   useful uses (lk_core1 + lk_core2 + ms): {int(med('useful_used'))} clauses used; the top 1% of the "
              f"clauses carry {med('useful_top1'):.2f} of the uses, the top 10% {med('useful_top10'):.2f}; half of "
              f"the uses need {med('useful_for50'):.3f} of the clauses, 90% need {med('useful_for90'):.3f}")
        cov = [term_cover(u) for u in us]
        print(f"   likeliest half of each constraint's terms: keeps {st.median(c[0] for c in cov):.2f} of its useful "
              f"uses with {st.median(c[1] for c in cov):.3f} of its clauses (median over constraints and seeds; "
              f"{int(st.median(c[2] for c in cov))} constraints with at least 10 uses)")
        occ = occurrences(inst)
        pr = [predictors(u, occ) for u in us]
        print("   rank correlation with the useful uses (median over the seeds):",
              ", ".join(f"{k} {st.median(p[k] for p in pr):+.2f}" for k in pr[0]))
        if same_family and len(us) > 1:
            uses = [[useful(c) if c["root_size"] > 0 else 0 for c in u["clauses"]] for u in us]
            ov, rc = stability(uses)
            print(f"   across seeds: {ov:.2f} of one seed's top 10% is in another's top 10%; rank correlation "
                  f"{rc:+.2f} (medians over the pairs)")
        print()
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--seeds", type=int, default=10)
    r.add_argument("--jobs", type=int, default=4)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return do_run(a) if a.cmd == "run" else do_report(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
