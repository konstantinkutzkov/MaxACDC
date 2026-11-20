"""Tests of the weighted encoder tools/acdcw.py (C07, step 2), without a solver.

Run from solver/:  python3 -m unittest discover -s tools/tests

- minimal_sets against listing every subset;
- with unit weights, the constraint of each variable equals tools/analysis/c17_inventory.py's model of MaxACDC's;
- on random small weighted formulas with hard clauses, by brute force over every assignment: the written clauses
  allow exactly the assignments that satisfy the kept constraints and the fixed literals, and the optimum does not
  change, under several option sets.
"""

from __future__ import annotations

import itertools
import random
import sys
import unittest
from collections import Counter, defaultdict
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import acdcw as A  # noqa: E402
import c17_inventory as inv  # noqa: E402
import gen  # noqa: E402
from wcnf import Instance, parse  # noqa: E402

OPTION_SETS = {
    "default": {},
    "all": dict(budget=0, nonstrict_budget=0, max_delay=-1),
    "strict only": dict(no_nonstrict=True, budget=0, max_delay=-1),
    "two terms": dict(budget=0, nonstrict_budget=0, max_delay=-1, max_terms=2),
    "one set": dict(budget=0, nonstrict_budget=0, max_delay=-1, max_sets=1),
    "tight budget": dict(budget=0.2, nonstrict_budget=0.2, max_delay=2, delay_like_maxacdc=True),
}


def options(**kw):
    o = A.parser().parse_args(["-"])
    for k, v in kw.items():
        setattr(o, k, v)
    return o


def value(assign, lit):
    return assign[abs(lit)] == (lit > 0)


def sat(clause, assign):
    return any(value(assign, x) for x in clause)


def brute_minimal(ws, bound):
    out = set()
    for k in range(1, len(ws) + 1):
        for s in itertools.combinations(range(len(ws)), k):
            t = sum(ws[i] for i in s)
            if t > bound and all(t - ws[j] <= bound for j in s):
                out.add(s)
    return out


def random_formula(rng, max_vars=8, unit=False):
    n = 2 + gen.below(rng, max_vars - 1)
    m = n + gen.below(rng, 4 * n + 1)
    lengths = [[2], [1, 2], [1, 2, 2, 3], [2, 3, 4]][gen.below(rng, 4)]
    weight = 1 if unit else (1, 5, 1000, 10**9)[gen.below(rng, 4)]
    hard = (0.0, 0.1, 0.3)[gen.below(rng, 3)]
    return gen.gen_maxsat(rng, n, m, lengths, weight, hard, rng.random() < 0.8)


class MinimalSets(unittest.TestCase):
    def test_against_every_subset(self):
        rng = random.Random(7)
        for _ in range(600):
            n = rng.randint(0, 9)
            ws = sorted((rng.choice([1, 1, 2, 3, 5, 1000, rng.randint(1, 50)]) for _ in range(n)), reverse=True)
            bound = rng.randint(0, sum(ws) + 1)
            got = A.minimal_sets(ws, bound, 10**6)
            want = brute_minimal(ws, bound)
            self.assertEqual(len(got), len(set(got)))
            self.assertEqual(set(got), want, (ws, bound))
            if want:
                self.assertIsNone(A.minimal_sets(ws, bound, len(want) - 1))


class UnitWeightsAsMaxACDC(unittest.TestCase):
    def test_same_constraints_as_the_model(self):
        rng = random.Random(11)
        compared = 0
        for _ in range(400):
            inst = random_formula(rng, unit=True)
            hard, soft, empty = A.clean(inst)
            if empty:
                continue
            s = inv.setup(inst.num_vars, hard, [c for _, c in soft])
            if s is None:
                continue
            soft_w = [(1, c) for c in s["soft"]]
            soft_occ, hard_occ = defaultdict(list), defaultdict(list)
            for i, (_, c) in enumerate(soft_w):
                for x in c:
                    soft_occ[x].append(i)
            for i, h in enumerate(s["hard"]):
                for x in h:
                    hard_occ[x].append(i)
            for cf in s["cons"]["fork"]:
                c = A.build(cf.var, cf.lit, True, soft_w, soft_occ, s["hard"], hard_occ)
                self.assertEqual(c.bound, cf.bound)
                self.assertEqual(c.lits, dict(cf.lits))
                self.assertEqual(sorted(t for _, t in c.conj), sorted(cf.conj))
                self.assertEqual(sorted(t for _, t in c.disj), sorted(cf.disj))
                self.assertEqual(sorted(c.esc), sorted(cf.esc))
                compared += 1
        self.assertGreater(compared, 1000)


class ExactAndFaithful(unittest.TestCase):
    """Brute force over the formula's variables; the auxiliary variables take their defined values (a term's
    auxiliary is true only when it must be, an escape's exactly when its R is all false), which is the best choice
    for them, and with at most 4 of them every assignment of them is tried as well."""

    def check(self, inst, o, name):
        r = A.encode_detail(inst, o)
        n = inst.num_vars
        added = r.out.hard[len(inst.hard):]
        if r.analysis is None or r.analysis.conflict:
            self.assertEqual(added, [], name)
            return 0
        aux = r.writer.aux if r.writer else {}
        hard, soft, _ = A.clean(inst)
        best_f = best_g = None
        for bits in range(2 ** n):
            x = {v: bool(bits >> (v - 1) & 1) for v in range(1, n + 1)}
            if not all(sat(h, x) for h in hard):
                continue
            cost = sum(w for w, c in soft if not sat(c, x))
            best_f = cost if best_f is None else min(best_f, cost)
            y = dict(x)
            for ref, v in aux.items():
                kind, lits = ref
                y[v] = all(value(x, l) for l in lits) if kind == "conj" else \
                    any(value(x, l) for l in lits) if kind == "disj" else not any(value(x, l) for l in lits)
            allowed = all(sat(c, y) for c in added)
            if len(aux) <= 4 and not allowed:
                for extra in range(2 ** len(aux)):
                    z = dict(x)
                    for k, v in enumerate(aux.values()):
                        z[v] = bool(extra >> k & 1)
                    self.assertFalse(all(sat(c, z) for c in added), f"{name}: the defined values are not the best")
            holds = all(value(x, u) for u in r.analysis.units) and all(self.holds(c, x) for c in r.kept)
            self.assertEqual(allowed, holds, f"{name}: assignment {x}")
            if allowed:
                best_g = cost if best_g is None else min(best_g, cost)
        self.assertEqual(best_f, best_g, f"{name}: the optimum changed")
        return 1

    @staticmethod
    def holds(c, x):
        if value(x, c.lit) or any(not any(value(x, l) for l in r) for r in c.esc):
            return True
        if c.kind == "one_clause":
            return False
        true = 0
        for w, (kind, lits) in c.terms:
            if kind == "lit":
                true += w * value(x, lits)
            elif kind == "conj":
                true += w * all(value(x, l) for l in lits)
            else:
                true += w * any(value(x, l) for l in lits)
        return true <= c.bound

    def test_random_weighted_formulas(self):
        rng = random.Random(5)
        done = Counter()
        for i in range(250):
            inst = random_formula(rng)
            text = A.encode_text(inst, options())[0]  # the written file parses back
            self.assertEqual(parse(text).soft, inst.soft)
            for name, kw in OPTION_SETS.items():
                done[name] += self.check(inst, options(**kw), f"instance {i}, {name}")
        self.assertGreater(min(done.values()), 150)

    def test_weighted_max_cut(self):
        rng = random.Random(9)
        for i in range(60):
            n = 4 + gen.below(rng, 6)
            edges = gen.graph_gnp(rng, n, 0.5) or [(0, 1)]
            text = f"{n} {len(edges)}\n" + "".join(f"{u + 1} {v + 1} {rng.choice([-1, 1]) * rng.randint(1, 100)}\n"
                                                    for u, v in edges)
            inst = parse(text, "maxcut")
            for name, kw in OPTION_SETS.items():
                self.check(inst, options(**kw), f"cut {i}, {name}")

    def test_empty_hard_clause_left_alone(self):
        inst = Instance(num_vars=2, hard=[()], soft=[(3, (1, 2)), (2, (-1,))])
        r = A.encode_detail(inst, options())
        self.assertIs(r.out, inst)
        self.assertEqual(r.stats["skipped"], "empty hard clause")


if __name__ == "__main__":
    unittest.main()
