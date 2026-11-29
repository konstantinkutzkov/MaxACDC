#!/usr/bin/env python3
"""C41, step 2 (21 Nov): the checks of WMaxACDC's encoder against tools/acdcw.py.

    python3 -I tools/analysis/c41_encoder_check.py ising [--jobs 6]
    python3 -I tools/analysis/c41_encoder_check.py random [--count 400] [--seed 1] [--max-vars 30]
    python3 -I tools/analysis/c41_encoder_check.py brute [--count 300] [--seed 1] [--max-vars 9] [--config ...]

WMaxACDC prints, with -acdc-encode-dump, the formula it computes the constraints from (its last round: the hard
and the weighted soft clauses under its level-0 assignment, after WMaxCDCL's first preprocessing), every
constraint it built (kind, preferred literal, bound), every constraint it kept (its form, and how many of its
terms; fewer under the cut) and every clause it wrote. tools/acdcw.py recomputes the constraints from that
formula (analyze, with the variables the preprocessing eliminated left out, as tools/analysis/c07_compare.py).

ising: Biq Mac's 48 Ising instances (data/converted/c07/ising/<name>.wcnf), MaxACDC's default switches.
  - the same constraints: for every variable and both kinds, the same kind, literal and bound;
  - the same constraints kept (acdcw.py's select with its defaults);
  - the same clauses as the file of C07's runs, <name>.acdcw.wcnf: the instances have no hard clauses, so every
    hard clause of that file is one acdcw.py added, and none of the forms here needs an auxiliary variable.
random: random weighted formulas of tools/fuzz.py's two draws (half with hard clauses, half Max 2-SAT), with
  both kinds and the delay gate but no budget, so that the two size estimates (the form written here, the plain
  form of acdcw.py) cannot matter:
  - the same constraints, as above, and one round without units (the dump is the last round);
  - the same constraints dropped by the gate, and the same ones kept.
brute: random small weighted formulas (with --long: hard clauses of 8 to 10 literals, whose escapes take the
  shared chains), under a configuration (default: MaxACDC's default switches):
  - the same constraints, as above;
  - the same assignments: an assignment of the free original variables that satisfies the hard clauses extends
    to the auxiliary variables so that every written clause holds exactly when it satisfies every kept
    constraint, each cut to the terms it kept (tools/analysis/c18_encode_test.py's DPLL decides the extension);
  - every escape left out (dead, nsdead) is refuted by unit propagation over the dumped hard clauses.
Exits with 1 on a difference.
"""
from __future__ import annotations

import argparse
import json
import random
import subprocess
import sys
import tempfile
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import acdcw as A  # noqa: E402
import c17_inventory as inv  # noqa: E402
from c18_encode_test import extends  # noqa: E402
from fuzz import instance_text, random_instance  # noqa: E402
from solver_input import original_input_flags  # noqa: E402
from wcnf import read as wcnf_read  # noqa: E402

SOLVER = HERE.parents[1]
REPO = SOLVER.parent
FORK = SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc"
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
GATE_ONLY = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-gate-hard-only", "-acdc-nonstrict"]
ISING = REPO / "data" / "converted" / "c07" / "ising"
KIND = {"counting": "counting", "one_clause": "preference", "void_count": "void_count", "void_alo": "void_alo"}


def parse_dump(text):
    d = {"vars": None, "level0": [], "hard": [], "soft": [], "clauses": [], "var": {}, "ns": {}, "dead": [],
         "nsdead": [], "kept": {}, "stats": {}}
    for line in text.splitlines():
        if line.startswith("c acdc-encode {"):
            d["stats"] = json.loads(line[len("c acdc-encode "):])
            continue
        if not line.startswith("c acdc-enc "):
            continue
        f = line.split()[2:]
        if f[0] == "vars":
            d["vars"] = int(f[1])
        elif f[0] == "level0":
            d["level0"] = [int(x) for x in f[1:-1]]
        elif f[0] == "hard":
            d["hard"].append(tuple(int(x) for x in f[1:-1]))
        elif f[0] == "soft":  # the weight first
            d["soft"].append((int(f[1]), tuple(int(x) for x in f[2:-1])))
        elif f[0] == "clause":
            d["clauses"].append(tuple(int(x) for x in f[1:-1]))
        elif f[0] in ("dead", "nsdead"):
            d[f[0]].append((int(f[1]), tuple(int(x) for x in f[2:-1])))
        elif f[0] == "kept":  # kept var|ns v form keep n
            d["kept"][(int(f[2]), f[1] == "var")] = (f[3], int(f[4]), int(f[5]))
        elif f[0] in ("var", "ns"):
            v, kind = int(f[1]), f[2]
            pref = int(f[4]) if len(f) > 4 and f[3] == "pref" else None
            bound = int(f[6]) if len(f) > 6 and f[5] == "bound" else None
            d[f[0]][v] = (kind, pref, bound)
    return d


def run(binary, flags, path, limit=20):
    cmd = [str(binary), *original_input_flags(binary), *flags, "-acdc-encode-dump", f"-cpu-lim={limit}", str(path)]
    out = subprocess.run(cmd, capture_output=True, text=True, timeout=10 * limit + 60).stdout
    return parse_dump(out)


def analysis(d):
    """acdcw.py's constraints on the dumped formula, and the variables the preprocessing eliminated."""
    gone = {v for part in ("var", "ns") for v, (k, _, _) in d[part].items() if k == "gone"}
    hard = [tuple(c) for c in d["hard"]] + [(x,) for x in d["level0"]]
    a = A.analyze(d["vars"], hard, list(d["soft"]), nonstrict=True, skip=frozenset(gone))
    return a, gone


def same_constraints(d, a, diffs):
    """Kind, literal and bound of every constraint; returns acdcw.py's constraints by (variable, strict)."""
    if a.conflict or a.rounds != 1 or a.units:
        diffs.append(f"the dumped formula takes {a.rounds} rounds and fixes {a.units}")
        return {}
    mine = {(c.var, c.strict): c for c in a.cons}
    for strict, theirs in ((True, d["var"]), (False, d["ns"])):
        for v, (kind, pref, bound) in theirs.items():
            if kind == "gone":
                continue
            c = mine.get((v, strict))
            label = f"variable {v} {'strict' if strict else 'non-strict'}"
            if c is None:
                diffs.append(f"{label}: WMaxACDC has {kind}, acdcw.py none")
            elif KIND.get(c.kind) != kind:
                diffs.append(f"{label}: WMaxACDC {kind}, acdcw.py {c.kind}")
            elif pref is not None and (pref != c.lit or bound != c.bound):
                diffs.append(f"{label}: WMaxACDC literal {pref} bound {bound}, acdcw.py {c.lit} {c.bound}")
        extra = [c for (v, s), c in mine.items() if s == strict and v not in theirs]
        diffs += [f"variable {c.var}: acdcw.py has {c.kind}, WMaxACDC nothing" for c in extra]
    return mine


def selection(a, args):
    o = A.parser().parse_args(["-"] + args)
    return A.select(a.cons, a.hard, a.soft, o)


# --------------------------------------------------------------------------------------------------------- ising
def check_ising(name, binary):
    diffs = []
    d = run(binary, DEFAULT, ISING / f"{name}.wcnf", limit=5)
    if d["vars"] is None:
        return name, ["no dump"], Counter()
    a, _ = analysis(d)
    same_constraints(d, a, diffs)
    kept, _ = selection(a, [])  # acdcw.py's defaults are MaxACDC's default switches
    mine = {(c.var, c.strict) for c in kept}
    if mine != set(d["kept"]):
        diffs.append(f"kept: {len(set(d['kept']) - mine)} only in WMaxACDC, {len(mine - set(d['kept']))} only in "
                     f"acdcw.py")
    route_a = wcnf_read(str(ISING / f"{name}.acdcw.wcnf"))
    want = Counter(tuple(sorted(c)) for c in route_a.hard)
    got = Counter(tuple(sorted(c)) for c in d["clauses"])
    if want != got:
        diffs.append(f"clauses: {sum((got - want).values())} only in WMaxACDC, {sum((want - got).values())} only in "
                     f"the file of C07's runs")
    forms = Counter(f for f, _, _ in d["kept"].values())
    forms["cut"] = sum(1 for _, k, n in d["kept"].values() if k < n)
    forms["clauses"] = len(d["clauses"])
    return name, diffs, forms


def do_ising(args):
    names = sorted(p.name[:-len(".wcnf")] for p in ISING.glob("*.wcnf") if not p.name.endswith(".acdcw.wcnf"))
    assert len(names) == 48, len(names)
    with ThreadPoolExecutor(args.jobs) as ex:
        results = list(ex.map(lambda s: check_ising(s, args.binary), names))
    total, bad = Counter(), 0
    for name, diffs, forms in results:
        total += forms
        for line in diffs[:5]:
            print(f"  {name}: {line}")
        bad += bool(diffs)
    print(f"{len(names) - bad} of {len(names)} instances identical; kept constraints by form {dict(total)}")
    return 1 if bad else 0


# -------------------------------------------------------------------------------------------------------- random
def do_random(args):
    outcome, total, ndiff = Counter(), Counter(), 0
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "inst.wcnf"
        for i in range(args.count):
            rng = random.Random(args.seed * 1000003 + i)
            path.write_text(instance_text(random_instance(rng, args.max_vars, max2sat=i % 2 == 1)))
            d = run(args.binary, GATE_ONLY, path)
            if d["vars"] is None:
                outcome["no dump"] += 1
                continue
            outcome["compared"] += 1
            diffs = []
            a, gone = analysis(d)
            mine = same_constraints(d, a, diffs)
            total["constraints"] += len(mine)
            total["gone"] += len(gone)
            if mine:
                kept, sel = selection(a, ["--budget", "0", "--nonstrict-budget", "0"])
                for key in ("gate_dropped", "ns_gate_dropped"):
                    if sel.get(key, 0) != d["stats"].get(key, 0):
                        diffs.append(f"{key}: WMaxACDC {d['stats'].get(key, 0)}, acdcw.py {sel.get(key, 0)}")
                if {(c.var, c.strict) for c in kept} != set(d["kept"]):
                    diffs.append("the constraints kept differ")
                total["gate_dropped"] += sel.get("gate_dropped", 0) + sel.get("ns_gate_dropped", 0)
                total["kept"] += len(kept)
                total["cut"] += sum(1 for _, k, n in d["kept"].values() if k < n)
                total.update(f for f, _, _ in d["kept"].values())
            for line in diffs[:5]:
                print(f"instance {i} ({'Max 2-SAT' if i % 2 else 'partial'}): {line}")
            ndiff += len(diffs)
    print(f"{args.count} formulas: {dict(outcome)}")
    print(f"constraints compared {total['constraints']}, dropped by the gate {total['gate_dropped']}, kept "
          f"{total['kept']} (one clause {total['one']}, plain {total['plain']}, sequential counter {total['seq']}, "
          f"totalizer {total['gte']}, cut {total['cut']}); variables gone {total['gone']}; differences {ndiff}")
    return 1 if ndiff else 0


# --------------------------------------------------------------------------------------------------------- brute
def holds(c, keep, value):
    """The constraint with its `keep` heaviest terms (acdcw.py's order) under value (literal -> 1 or -1)."""
    if value(c.lit) == 1 or any(all(value(r) == -1 for r in R) for R in c.esc):
        return True
    if c.kind == "one_clause":
        return False
    total = 0
    for w, (kind, x) in A.terms_of(c)[:keep]:
        if kind == "lit":
            true = value(x) == 1
        elif kind == "conj":
            true = all(value(y) == 1 for y in x)
        else:
            true = any(value(y) == 1 for y in x)
        total += w if true else 0
    return total <= c.bound


def test_brute(text, binary, flags, tmp):
    path = Path(tmp) / "inst.wcnf"
    path.write_text(text)
    d = run(binary, flags, path)
    if d["vars"] is None:
        return "no dump", 0, None
    a, gone = analysis(d)
    diffs = []
    mine = same_constraints(d, a, diffs)
    if diffs:
        return "differs", 0, diffs
    n = d["vars"]
    level0 = {abs(x) for x in d["level0"]}
    free = [v for v in range(1, n + 1) if v not in level0 and v not in gone]
    kept = []
    for key, (form, keep, nterms) in d["kept"].items():
        c = mine.get(key)
        if c is None:
            return "differs", 0, [f"WMaxACDC kept {key}, which acdcw.py has not"]
        if form != "one" and nterms != len(A.terms_of(c)):
            return "differs", 0, [f"{key}: {nterms} terms in WMaxACDC, {len(A.terms_of(c))} in acdcw.py"]
        kept.append((c, keep))
    nv = max([n] + [abs(x) for cl in d["clauses"] for x in cl])
    checked = 0
    for m in range(2 ** len(free)):
        val = [0] * (n + 1)
        for x in d["level0"]:
            val[abs(x)] = 1 if x > 0 else -1
        for i, v in enumerate(free):
            val[v] = 1 if (m >> i) & 1 else -1
        value = lambda x, val=val: val[abs(x)] if x > 0 else -val[abs(x)]  # noqa: E731
        if not all(any(value(x) == 1 for x in h) for h in d["hard"]):
            continue
        expected = all(holds(c, keep, value) for c, keep in kept)
        actual = extends(nv, d["clauses"], [v if val[v] == 1 else -v for v in free])
        if expected != actual:
            return "differs", checked, [f"assignment {[v if val[v] == 1 else -v for v in free]}: the kept constraints "
                                        f"{'hold' if expected else 'fail'}, the clauses "
                                        f"{'extend' if actual else 'do not'}"]
        checked += 1
    for v, h in d["dead"] + d["nsdead"]:  # the escapes left out are refuted by unit propagation
        prop = inv.Prop(n, d["hard"] + [(x,) for x in d["level0"]])
        if prop.empty or not (all(prop.assign(u) for u in prop.root_units) and prop.propagate()):
            return "differs", checked, ["the dumped hard clauses conflict at the root"]
        prefs = [p for p in (d["var"].get(v, (None, None, None))[1], d["ns"].get(v, (None, None, None))[1]) if p]
        np = [p for p in prefs if -p in h]
        if not np:
            return "differs", checked, [f"variable {v}: an escape {h} left out without its literal"]
        refuted = not all(prop.assign(-r) for r in h if r != -np[0]) or not prop.propagate()
        if not refuted:
            return "differs", checked, [f"variable {v}: the escape of {h} is left out but not refuted"]
    stats = Counter(f for f, _, _ in d["kept"].values())
    stats["cut"] = sum(1 for _, k, nt in d["kept"].values() if k < nt)
    stats["esc_clauses_pair"] = d["stats"].get("esc_clauses_pair", 0)
    stats["esc_clauses_chain"] = d["stats"].get("esc_clauses_chain", 0)
    stats["term_aux"] = d["stats"].get("term_aux", 0)
    stats["dead"] = len(d["dead"]) + len(d["nsdead"])
    # step 3: the auxiliary variables written out, kept, decided last, and the skips
    stats["inline"] = sum(d["stats"].get(k, 0) for k in ("inline_esc", "inline_chain", "inline_term",
                                                         "inline_counter"))
    for k in ("aux", "comp_decisions", "comp_conflicts", "comp_missed", "sbsm_skipped", "elim_skipped"):
        stats[k] = d["stats"].get(k, 0)
    return "ok", checked, stats


def long_instance(rng):
    """tools/analysis/c18_encode_test.py's long instances, with weights: hard clauses of 8 to 10 negative
    literals and a positive soft unit on every variable, so that the escapes take the shared chains, and random
    binary and ternary soft clauses; the weights from 1 to 5 or from 1 to 1000."""
    top = rng.choice((5, 1000))
    n = rng.randint(9, 11)
    lines = []
    for _ in range(rng.randint(1, 3)):
        m = rng.randint(8, n)
        lines.append("h " + " ".join(str(-v) for v in rng.sample(range(1, n + 1), m)) + " 0")
    for v in range(1, n + 1):
        lines.append(f"{rng.randint(1, top)} {v} 0")
    for _ in range(rng.randint(0, 2 * n)):
        k = rng.choice((2, 2, 3))
        vs = rng.sample(range(1, n + 1), k)
        lines.append(f"{rng.randint(1, top)} " + " ".join(str(v * rng.choice((1, -1))) for v in vs) + " 0")
    return "\n".join(lines) + "\n"


def do_brute(args):
    flags = args.config.split() if args.config else DEFAULT
    status, stats, assignments = Counter(), Counter(), 0
    with tempfile.TemporaryDirectory() as tmp:
        for i in range(args.count):
            rng = random.Random(args.seed * 1000003 + i)
            text = long_instance(rng) if args.long else \
                instance_text(random_instance(rng, args.max_vars, max2sat=i % 2 == 1))
            st, checked, info = test_brute(text, args.binary, flags, tmp)
            status[st] += 1
            assignments += checked
            if st == "differs":
                print(f"FAILED on instance {i} of seed {args.seed}: {info[0]}")
                print(text)
                return 1
            if info:
                stats.update(info)
    print(f"{' '.join(flags)}: {dict(status)}; assignments checked {assignments}; {dict(stats)}")
    return 0


# ------------------------------------------------------------------------------------------------------- maxacdc
MAXACDC = SOLVER / "results" / "raw" / "c35_hour" / "maxacdc"  # MaxACDC's default binary, 40a3860d429f
SAME = ("units", "one_clause", "counting", "void_count", "void_alo", "form_plain", "form_seq", "form_gte",
        "esc_clauses_pair", "esc_clauses_chain", "rounds", "esc_dead", "esc_units", "ns_built", "ns_void", "ns_units",
        "gate_dropped", "ns_gate_dropped", "budget_kept", "ns_kept")


def do_maxacdc(args):
    """Unit weights: WMaxACDC and MaxACDC on the same unweighted formulas, both kinds, with -acdc-delay-maxacdc
    (C43, 21 Nov: since the orientation counts every soft clause, the frozen MaxACDC 40a3860d429f matches WMaxACDC
    with --orient-short, and the MaxACDC built since C43 matches it without, given with --maxacdc)
    under the gate. Where the two preprocessings leave the same formula, the counts that MaxACDC's inlining of
    auxiliary variables (C18, step 7b; WMaxACDC's step 3) does not touch must be equal: the constraints by kind,
    the forms, the escapes by encoding, the rounds and units, the gate and the budget."""
    configs = [["-acdc-encode", "-acdc-nonstrict"],
               ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
                "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]]
    outcome, ndiff, forms = Counter(), 0, Counter()
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "inst.wcnf"
        for i in range(args.count):
            rng = random.Random(args.seed * 1000003 + i)
            path.write_text(instance_text(random_instance(rng, args.max_vars, unweighted=True, max2sat=i % 2 == 1)))
            for flags in configs:
                mine = run(args.binary, flags + (["-acdc-delay-maxacdc"] if "-acdc-max-delay=5" in flags else [])
                           + (["-acdc-orient-short"] if args.orient_short else []), path)
                cmd = [str(args.maxacdc), *original_input_flags(args.maxacdc), *flags, "-acdc-encode-dump", str(path)]
                out = subprocess.run(cmd, capture_output=True, text=True, timeout=120).stdout
                theirs = parse_dump(out.replace("c acdc-enc soft ", "c acdc-enc soft 1 "))
                if mine["vars"] is None or theirs["vars"] is None:
                    outcome["no dump"] += 1
                    continue
                key = lambda d: (sorted(d["hard"]), sorted(d["soft"]), sorted(d["level0"]),  # noqa: E731
                                 sorted(v for v, (k, _, _) in d["var"].items() if k == "gone"))
                if key(mine) != key(theirs):
                    outcome["other formula"] += 1
                    continue
                outcome["compared"] += 1
                diffs = [f"{k}: WMaxACDC {mine['stats'].get(k)}, MaxACDC {theirs['stats'].get(k)}" for k in SAME
                         if mine["stats"].get(k, 0) != theirs["stats"].get(k, 0)]
                diffs += [f"variable {v}: WMaxACDC {mine[p].get(v)}, MaxACDC {theirs[p].get(v)}"
                          for p in ("var", "ns") for v in set(mine[p]) | set(theirs[p])
                          if mine[p].get(v) != theirs[p].get(v)]
                forms.update({k: mine["stats"].get(k, 0) for k in ("form_plain", "form_seq", "form_gte",
                                                                    "esc_clauses_pair", "esc_clauses_chain")})
                for line in diffs[:5]:
                    print(f"instance {i} ({' '.join(flags[:2])}...): {line}")
                ndiff += len(diffs)
    print(f"{args.count} formulas x {len(configs)} configurations: {dict(outcome)}; {dict(forms)}; differences {ndiff}")
    return 1 if ndiff else 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("mode", choices=["ising", "random", "brute", "maxacdc"])
    ap.add_argument("--count", type=int, default=None)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--max-vars", type=int, default=None)
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--config", default="", help="brute: the switches (default: MaxACDC's default)")
    ap.add_argument("--long", action="store_true", help="brute: long hard clauses, whose escapes take the chains")
    ap.add_argument("--binary", type=Path, default=FORK)
    ap.add_argument("--maxacdc", type=Path, default=MAXACDC,
                    help="maxacdc: the MaxACDC binary (default: 40a3860d429f, whose orientation is the one before C43)")
    ap.add_argument("--orient-short", action="store_true",
                    help="maxacdc: WMaxACDC with -acdc-orient-short, the orientation before C43 (21 Nov)")
    a = ap.parse_args(argv[1:])
    if a.mode == "ising":
        return do_ising(a)
    if a.mode in ("random", "maxacdc"):
        a.count = a.count or 400
        a.max_vars = a.max_vars or 30
        return do_random(a) if a.mode == "random" else do_maxacdc(a)
    a.count = a.count or 300
    a.max_vars = a.max_vars or 9
    return do_brute(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
