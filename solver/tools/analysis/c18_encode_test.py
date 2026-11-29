#!/usr/bin/env python3
"""C18, step 4: brute-force test of the encoder of -acdc-encode (solver/PLAN.md, C18).

    python3 -I tools/analysis/c18_encode_test.py [--count 300] [--seed 1] [--max-vars 8] [--long] [--nonstrict]

For random small unweighted instances (tools/fuzz.py, random_instance; with --long, instances with
hard clauses of 8 to 10 negative literals and a positive soft unit on every variable, so that the
escapes take the shared chains, and counting constraints with many terms), the fork runs with
-acdc-encode -acdc-encode-dump and prints the formula it computes the constraints from (the hard and
soft clauses under its level-0 assignment, after MaxCDCL's preprocessing), its constraints and every
clause it writes. The test recomputes the constraints from that formula with
tools/analysis/c17_inventory.py (Lemma 2.4' in the fork's orientation) and checks:
  1. the same constraints: for every free variable the same kind (fixed, preference, counting, void
     by count or by an at-least-one clause), preferred literal and bound;
  2. the same assignments: an assignment of the free original variables that satisfies the hard
     clauses extends to the auxiliary variables so that every written clause holds exactly when it
     satisfies every constraint (a small DPLL over the auxiliary variables decides the extension);
  3. C18, step 7c: every escape that the fork leaves out (c acdc-enc dead) is refuted by unit
     propagation over the dumped hard clauses (every literal of its rest false gives a conflict), so it
     can never hold. The dumped formula is the one after the fork's rounds of simplification.
Instances whose hard clauses are unsatisfiable (no dump) and instances with a variable that
MaxCDCL's preprocessing eliminated (gone) are counted and skipped.

C47 step 2 (23 Nov): with --dedup the fork runs with -acdc-dedup as well, which writes each identical clause once;
the three checks are the same.

C33 (19 Nov): with --nonstrict the fork runs with -acdc-nonstrict as well, and the test also recomputes
every variable's non-strict constraint of its non-preferred literal (c17_inventory.build for -l_v with the
bound one higher; notes/c33_design.md) and checks the same three points for it: its kind, literal and bound
(the dump's `c acdc-enc ns` lines), the written clauses holding exactly when every constraint of both kinds
holds, and its escapes left out (`c acdc-enc nsdead`) refuted.
"""
from __future__ import annotations

import argparse
import json
import random
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import c17_inventory as inv  # noqa: E402
from fuzz import instance_text, random_instance  # noqa: E402

FORK = inv.FORK
EXTRA = []  # C47 step 2: -acdc-dedup with --dedup


def parse_dump(text):
    d = {"vars": None, "level0": [], "hard": [], "soft": [], "clauses": [], "var": {}, "dead": [], "ns": {},
         "nsdead": []}
    for line in text.splitlines():
        if not line.startswith("c acdc-enc "):
            continue
        f = line.split()[2:]
        if f[0] == "vars":
            d["vars"] = int(f[1])
        elif f[0] == "level0":
            d["level0"] = [int(x) for x in f[1:-1]]
        elif f[0] in ("dead", "nsdead"):
            d[f[0]].append((int(f[1]), tuple(int(x) for x in f[2:-1])))
        elif f[0] in ("hard", "soft", "clause"):
            d["clauses" if f[0] == "clause" else f[0]].append(tuple(int(x) for x in f[1:-1]))
        elif f[0] in ("var", "ns"):
            v, kind = int(f[1]), f[2]
            pref = int(f[4]) if len(f) > 4 and f[3] == "pref" else None
            bound = int(f[6]) if len(f) > 6 and f[5] == "bound" else None
            d[f[0]][v] = (kind, pref, bound)
    return d


def extends(nv, clauses, alpha):
    """Do the clauses hold for alpha (a list of literals) and some values of the other variables?"""
    prop = inv.Prop(nv, clauses)
    if prop.empty or not all(prop.assign(u) for u in prop.root_units):
        return False
    if not all(prop.assign(x) for x in alpha):
        return False
    others = sorted({abs(x) for c in clauses for x in c} - {abs(x) for x in alpha})

    def dpll():
        if not prop.propagate():
            return False
        for v in others:
            if prop.val[v] == 0:
                pos = len(prop.trail)
                for lit in (-v, v):
                    if prop.assign(lit) and dpll():
                        return True
                    prop.backtrack(pos)
                return False
        return True

    return dpll()


def long_instance(rng):
    """Hard clauses of 8 to 10 negative literals, a positive soft unit on every variable (so every
    variable prefers its positive literal and each hard clause is an escape of all its variables),
    and random binary and ternary soft clauses."""
    n = rng.randint(9, 11)
    lines = []
    for _ in range(rng.randint(1, 3)):
        m = rng.randint(8, n)
        lines.append("h " + " ".join(str(-v) for v in rng.sample(range(1, n + 1), m)) + " 0")
    for v in range(1, n + 1):
        lines.append(f"1 {v} 0")
    for _ in range(rng.randint(0, 2 * n)):
        k = rng.choice((2, 2, 3))
        vs = rng.sample(range(1, n + 1), k)
        lines.append("1 " + " ".join(str(v * rng.choice((1, -1))) for v in vs) + " 0")
    return "\n".join(lines) + "\n"


def nonstrict(s, cf):
    """C33: the non-strict constraint of the non-preferred literal -cf.lit, classified as the fork's are."""
    hard_occ = {}
    for i, h in enumerate(s["hard"]):
        for x in h:
            hard_occ.setdefault(x, []).append(i)
    c = inv.build(cf.var, -cf.lit, s["soft"], s["soft_occ"], s["hard"], hard_occ)
    c.bound += 1
    c.kind = ("fixed" if not c.esc else "preference") if c.bound < 0 else "bound"
    c.void = ""
    inv.classify_void(c, s["prop"], s["hard"], hard_occ)
    return c


def same_kind(v, c, entry, what):
    """Check 1 for one constraint: the fork's kind, literal and bound (entry) against the recomputed c."""
    kind, pref, bound = entry
    if c.void in ("count", "alo"):
        assert kind == "void_" + c.void, f"variable {v} ({what}): void {c.void}, the fork says {kind}"
        return
    want = {"fixed": "fixed", "preference": "preference", "bound": "counting"}[c.kind]
    assert kind == want, f"variable {v} ({what}): kind {want}, the fork says {kind}"
    assert pref == c.lit, f"variable {v} ({what}): literal {c.lit}, the fork says {pref}"
    if want != "fixed":
        assert bound == c.bound, f"variable {v} ({what}): bound {c.bound}, the fork says {bound}"


def test_one(inst_text, tmp, ns=False):
    path = Path(tmp) / "inst.wcnf"
    path.write_text(inst_text)
    out = subprocess.run([str(FORK), "-no-acdc-low-degree", "-acdc-encode"] + (["-acdc-nonstrict"] if ns else [])
                         + (["-acdc-orient-short"] if inv.ORIENT_SHORT else []) + EXTRA + ["-acdc-encode-dump",
                         str(path)], capture_output=True, text=True, timeout=60).stdout
    d = parse_dump(out)
    stats = [line for line in out.splitlines() if line.startswith("c acdc-encode {")]
    d["stats"] = json.loads(stats[-1][len("c acdc-encode "):]) if stats else {}
    if d["vars"] is None:
        return "no_dump", None
    if any(k == "gone" for k, _, _ in d["var"].values()):
        return "gone", None
    n = d["vars"]
    s = inv.setup(n, d["hard"] + [(x,) for x in d["level0"]], d["soft"])
    assert s is not None, "the dumped hard clauses conflict at the root"
    level0 = {abs(x) for x in d["level0"]}
    free = [v for v in range(1, n + 1) if v not in level0]
    assert set(free) == set(s["free"]), "the free variables differ"
    cons = {c.var: c for c in s["cons"]["fork"]}
    ncons = {v: nonstrict(s, cons[v]) for v in free} if ns else {}  # C33
    assert ns or not d["ns"], "the fork printed non-strict constraints without -acdc-nonstrict"
    # 1. the same constraints
    for v in free:
        same_kind(v, cons[v], d["var"].get(v, (None, None, None)), "strict")
        if ns:
            same_kind(v, ncons[v], d["ns"].get(v, (None, None, None)), "non-strict")
    # 2. the same assignments
    nv = max([n] + [abs(x) for c in d["clauses"] for x in c])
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
        expected = all(inv.holds(c, value) for c in list(cons.values()) + list(ncons.values()))
        actual = extends(nv, d["clauses"], [v if val[v] == 1 else -v for v in free])
        assert expected == actual, f"assignment {[v if val[v] == 1 else -v for v in free]}: constraints " \
                                   f"{'hold' if expected else 'fail'}, the clauses {'extend' if actual else 'do not'}"
        checked += 1
    # 3. the escapes left out are refuted by unit propagation over the hard clauses
    for v, h, kind, pref in [(v, h) + d["var"].get(v, (None, None, None))[:2] for v, h in d["dead"]] + \
            [(v, h) + d["ns"].get(v, (None, None, None))[:2] for v, h in d["nsdead"]]:
        assert pref is not None and -pref in h, f"variable {v}: an escape {h} left out without -{pref}"
        prop = inv.Prop(n, d["hard"] + [(x,) for x in d["level0"]])
        assert not prop.empty and all(prop.assign(u) for u in prop.root_units) and prop.propagate(), \
            "the dumped hard clauses conflict at the root"
        refuted = not all(prop.assign(-r) for r in h if r != -pref) or not prop.propagate()
        assert refuted, f"variable {v}: the escape of the hard clause {h} is left out but not refuted"
    forms = Counter({k: d["stats"].get(k, 0) for k in ("form_plain", "form_seq", "form_gte", "esc_clauses_pair",
                                                     "esc_clauses_chain", "term_aux")})
    forms["escapes_left_out"] = len(d["dead"]) + len(d["nsdead"])
    kinds = Counter(k for k, _, _ in d["var"].values()) + Counter("ns_" + k for k, _, _ in d["ns"].values())
    return "ok", (len(free), checked, kinds + forms)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--count", type=int, default=300)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--max-vars", type=int, default=8)
    ap.add_argument("--long", action="store_true")
    ap.add_argument("--nonstrict", action="store_true", help="C33: with -acdc-nonstrict, both kinds of constraint")
    ap.add_argument("--orient-short", action="store_true",
                    help="C43: with -acdc-orient-short, the orientation by unit and binary soft clauses only")
    ap.add_argument("--dedup", action="store_true",
                    help="C47 step 2: with -acdc-dedup, each identical clause written once (the same assignments)")
    a = ap.parse_args(argv[1:])
    inv.ORIENT_SHORT = a.orient_short  # C43
    if a.dedup:
        EXTRA.append("-acdc-dedup")
    status, kinds, assignments = Counter(), Counter(), 0
    with tempfile.TemporaryDirectory() as tmp:
        for i in range(a.count):
            rng = random.Random(a.seed * 1000003 + i)
            text = long_instance(rng) if a.long else instance_text(random_instance(rng, a.max_vars, unweighted=True))
            try:
                st, info = test_one(text, tmp, a.nonstrict)
            except AssertionError as e:
                print(f"FAILED on instance {i} of seed {a.seed}: {e}")
                print(text)
                return 1
            status[st] += 1
            if info:
                assignments += info[1]
                kinds.update(info[2])
    print(f"passed: {dict(status)}; assignments checked {assignments}; constraints by kind {dict(kinds)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
