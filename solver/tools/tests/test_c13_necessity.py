"""Tests of the necessity test tools/analysis/c13_necessity.py (C13, step 7b).

Run from solver/:  python3 -m unittest discover -s tools/tests
"""

from __future__ import annotations

import itertools
import random
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOLVER / "tools" / "analysis"))
sys.path.insert(0, str(SOLVER / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import c13_necessity as NC  # noqa: E402
import c13_trace as T  # noqa: E402
from test_c13_trace import a_rec, c_rec, k_rec, r_rec, t_rec, u, write_gz  # noqa: E402

BINARY = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"

# literals of the hand-made traces: x y a b z are the variables 0..4; a literal is 2 * variable, plus 1 if negated
X, NX, Y, NY, A_, NA, B_, NB, Z, NZ = range(10)


def naive_up(clauses, assume):
    """Unit propagation by repeating over all clauses. (conflict, the literals that are true)."""
    val = set()
    for l in assume:
        if (l ^ 1) in val:
            return True, None
        val.add(l)
    changed = True
    while changed:
        changed = False
        for c in clauses:
            if any(l in val for l in c):
                continue
            open_ = [l for l in c if (l ^ 1) not in val]
            if not open_:
                return True, None
            if len(open_) == 1:
                val.add(open_[0])
                changed = True
    return False, val


def dpll(clauses, assume):
    """True if the clauses and the assumed literals are satisfiable. A small complete procedure, for the tests."""
    cls = [tuple(c) for c in clauses] + [(l,) for l in assume]
    if any(len(c) == 0 for c in cls):
        return False

    def solve(cls):
        while True:
            unit = next((c[0] for c in cls if len(c) == 1), None)
            if unit is None:
                break
            new = []
            for c in cls:
                if unit in c:
                    continue
                if (unit ^ 1) in c:
                    c = tuple(l for l in c if l != (unit ^ 1))
                    if not c:
                        return False
                new.append(c)
            cls = new
        if not cls:
            return True
        l = cls[0][0]
        return solve(cls + [(l,)]) or solve(cls + [(l ^ 1,)])

    return solve(cls)


def brute_sat(clauses, assume, nvars):
    for bits in itertools.product((0, 1), repeat=nvars):
        lit_true = lambda l: bits[l >> 1] == (0 if l & 1 else 1)
        if all(lit_true(l) for l in assume) and all(any(lit_true(l) for l in c) for c in clauses):
            return True
    return False


def random_cnf(rng, nvars, nclauses):
    out = []
    for _ in range(nclauses):
        vs = rng.sample(range(nvars), rng.randint(2, min(4, nvars)))
        out.append(tuple(2 * v + rng.randint(0, 1) for v in vs))
    return out


def build(clauses, nvars):
    p = NC.Prop(nvars)
    for i, c in enumerate(clauses):
        p.add(T.clause_hash(c) + i, c)
    return p


def invariant(p, expected):
    """Every clause is in the watch lists of its first two literals, and nowhere else."""
    seen = {}
    for lit, ws in enumerate(p.watch):
        for cl in ws:
            seen.setdefault(id(cl), []).append(lit)
    assert len(seen) == expected, (len(seen), expected)
    for cls in p.by_hash.values():
        for cl in cls:
            assert sorted(seen[id(cl)]) == sorted(cl.l[:2]), (cl.l, seen[id(cl)])


class PropagationTest(unittest.TestCase):
    def test_dpll_against_brute_force(self):
        rng = random.Random(1)
        for _ in range(300):
            n = rng.randint(3, 8)
            cnf = random_cnf(rng, n, rng.randint(2, 14))
            assume = [2 * v + rng.randint(0, 1) for v in rng.sample(range(n), rng.randint(0, 3))]
            self.assertEqual(dpll(cnf, assume), brute_sat(cnf, assume, n), (cnf, assume))

    def test_propagation_against_the_naive_one(self):
        rng = random.Random(2)
        for _ in range(500):
            n = rng.randint(4, 12)
            cnf = random_cnf(rng, n, rng.randint(3, 25))
            assume = [2 * v + rng.randint(0, 1) for v in rng.sample(range(n), rng.randint(0, min(5, n)))]
            p = build(cnf, n)
            ok = p.assume_all(assume)
            conflict, true_lits = naive_up(cnf, assume)
            self.assertEqual(not ok, conflict, (cnf, assume))
            if ok:
                self.assertEqual({l for l in range(2 * n) if p.val[l] == 1}, true_lits, (cnf, assume))
            p.reset()
            self.assertTrue(all(v == 0 for v in p.val))
            invariant(p, len(cnf))

    def test_propagation_that_conflicts_is_sound(self):
        rng = random.Random(3)
        for _ in range(500):
            n = rng.randint(4, 10)
            cnf = random_cnf(rng, n, rng.randint(3, 20))
            assume = [2 * v + rng.randint(0, 1) for v in rng.sample(range(n), rng.randint(0, 4))]
            p = build(cnf, n)
            if not p.assume_all(assume):
                self.assertFalse(dpll(cnf, assume), (cnf, assume))

    def test_refuted_leaves_the_structure_as_it_was(self):
        rng = random.Random(4)
        for _ in range(300):
            n = rng.randint(5, 12)
            cnf = random_cnf(rng, n, rng.randint(4, 24))
            node = [2 * v + rng.randint(0, 1) for v in rng.sample(range(n), rng.randint(0, 3))]
            p = build(cnf, n)
            ok = p.assume_all(node)
            before = (list(p.val), list(p.trail))
            for _ in range(5):
                assume = [2 * v + rng.randint(0, 1) for v in rng.sample(range(n), rng.randint(1, 4))]
                extra = random_cnf(rng, n, rng.randint(0, 3)) + ([(2 * rng.randrange(n),)] if rng.random() < 0.3 else [])
                got = NC.refuted(p, ok, assume, extra)
                want, _ = naive_up(cnf + extra, node + assume)
                self.assertEqual(got, want, (cnf, node, assume, extra))
                self.assertEqual((list(p.val), list(p.trail)), before)
                invariant(p, len(cnf))
            p.reset()

    def test_remove_and_add_clauses(self):
        rng = random.Random(5)
        n = 8
        cnf = random_cnf(rng, n, 20)
        hashes = [T.clause_hash(c) + i for i, c in enumerate(cnf)]
        p = NC.Prop(n)
        for h, c in zip(hashes, cnf):
            p.add(h, c)
        keep = list(range(20))
        for _ in range(40):
            i = rng.choice(keep)
            self.assertTrue(p.remove(hashes[i]))
            keep.remove(i)
            invariant(p, len(keep))
            assume = [2 * v + rng.randint(0, 1) for v in rng.sample(range(n), 3)]
            conflict, _ = naive_up([cnf[j] for j in keep], assume)
            self.assertEqual(not p.assume_all(assume), conflict)
            p.reset()
            p.add(hashes[i], cnf[i])
            keep.append(i)
        self.assertFalse(p.remove(12345))  # a clause that is not there


def trace(tmp: Path, parts, nvars=5, fields=None) -> Path:
    path = tmp / "t.gz"
    write_gz(path, b"H" + u(nvars) + b"".join(parts) + (t_rec(fields) if fields else b""))
    return path


def results(parts, nvars=5, use_sat=True):
    out = []
    with tempfile.TemporaryDirectory() as d:
        summary, problems = NC.analyze(trace(Path(d), parts, nvars), on_group=out.append, use_sat=use_sat)
    return out, summary, problems


class ClassesTest(unittest.TestCase):
    def test_not_needed(self):
        # x -> y, and y is false at the node: propagation refutes {x} without the constraints
        out, _, problems = results([a_rec((NX, Y)), b"Z", c_rec(1, 1, 0, (NY,)), k_rec(1, 0, 1, X, (X,), (), [])])
        self.assertEqual((out[0]["class_d"], out[0]["class_0"]), ("N", "N"))
        self.assertEqual(problems, [])

    def test_logical(self):
        # (-x y z) with {x} is satisfiable; the constraints, with a at the node, force -y and -z
        parts = [a_rec((NX, Y, Z)), b"Z", c_rec(1, 1, 0, (A_,)), k_rec(1, 0, 1, X, (X,), (), [(NY, NA), (NZ, NA)])]
        out, _, problems = results(parts)
        self.assertEqual((out[0]["class_d"], out[0]["class_0"]), ("L", "L"))
        self.assertTrue(out[0]["with_e"])
        self.assertEqual(problems, [])

    def test_by_propagation(self):
        # four clauses on a and b are unsatisfiable, and propagation finds nothing; the explanation -a (with x)
        # is the case split that lets it finish
        parts = [a_rec((A_, B_)), a_rec((A_, NB)), a_rec((NA, B_)), a_rec((NA, NB)), b"Z",
                 c_rec(1, 1, 0, ()), k_rec(1, 0, 1, X, (X,), (), [(NA, NX)])]
        out, _, problems = results(parts)
        self.assertEqual((out[0]["class_d"], out[0]["class_0"]), ("P", "P"))
        self.assertTrue(out[0]["with_e"])
        self.assertEqual(problems, [])

    def test_a_fix_uses_the_negation_of_the_learned_clause(self):
        # (-x z) (-z -y) give x -> -y, so (-x -y) is implied: refuted by propagation, not needed
        parts = [a_rec((NX, Z)), a_rec((NZ, NY)), b"Z", c_rec(1, 1, 0, ()), k_rec(1, 1, 0, X, (), (NX, NY), [])]
        out, _, problems = results(parts)
        self.assertEqual(out[0]["A"], (X, Y))
        self.assertEqual((out[0]["class_d"], out[0]["class_0"]), ("N", "N"))
        self.assertEqual(problems, [])
        # (-x -y) is not implied by (-x z) alone: logical
        parts = [a_rec((NX, Z)), a_rec((NZ, A_)), b"Z", c_rec(1, 1, 0, ()), k_rec(1, 1, 1, X, (), (NX, NY), [(NY, NX)])]
        out, _, problems = results(parts)
        self.assertEqual((out[0]["class_d"], out[0]["class_0"]), ("L", "L"))

    def test_the_database_at_the_time_and_at_the_start(self):
        # a learned clause pair makes {x} refuted by propagation under D in the second call, not under D0
        parts = [a_rec((NX, Y, Z)), b"Z",
                 c_rec(1, 1, 0, (A_,)), k_rec(1, 0, 1, X, (X,), (), [(NY, NA), (NZ, NA)]),
                 c_rec(2, 1, 1, ()), a_rec((NX, Y)), a_rec((NX, NY)),
                 k_rec(2, 0, 1, X, (X,), (), [])]
        out, _, problems = results(parts)
        self.assertEqual((out[0]["class_d"], out[0]["class_0"]), ("L", "L"))
        self.assertEqual((out[1]["class_d"], out[1]["class_0"]), ("N", "L"))
        self.assertEqual(problems, [])
        # and a clause that is removed again
        parts = parts[:-3] + [a_rec((NX, Y)), a_rec((NX, NY)), r_rec((NX, NY)), k_rec(2, 0, 1, X, (X,), (), [])]
        out, _, problems = results(parts)
        self.assertEqual(out[1]["class_d"], "L")

    def test_problems_are_reported(self):
        # explanations that do not reproduce the contradiction
        parts = [a_rec((NX, Y, Z)), b"Z", c_rec(1, 1, 0, (A_,)), k_rec(1, 0, 1, X, (X,), (), [])]
        _, summary, problems = results(parts)
        self.assertTrue(any("do not reproduce" in p or "does not reproduce" in p for p in problems), problems)
        # an unused contradiction that propagation does not refute
        parts = [a_rec((NX, Y, Z)), b"Z", c_rec(1, 1, 0, (A_,)), k_rec(1, 0, 0, X, (X,), (), [])]
        _, summary, problems = results(parts)
        self.assertTrue(any("unused" in p for p in problems), problems)
        # a node whose assignment conflicts with the database
        parts = [a_rec((NX, Y)), b"Z", c_rec(1, 1, 0, (X, NY)), k_rec(1, 0, 0, Z, (Z,), (), [])]
        _, summary, problems = results(parts)
        self.assertTrue(any("conflicts with the database" in p for p in problems), problems)

    def test_variables_that_are_announced_later(self):
        # the encodings of the bound add variables during the search: a second 'H' before the clauses that use them
        N5, NN5 = 10, 11  # a variable that does not exist in the first header
        parts = [a_rec((NX, Y, Z)), b"Z", c_rec(1, 1, 0, (A_,)), b"H" + u(7), a_rec((N5, NY)),
                 k_rec(1, 0, 1, X, (X,), (), [(NY, NA), (NZ, NA)])]
        out, summary, problems = results(parts)
        self.assertEqual(problems, [])
        self.assertEqual((out[0]["class_d"], out[0]["class_0"]), ("L", "L"))

    def test_without_the_sat_solver(self):
        parts = [a_rec((NX, Y)), b"Z", c_rec(1, 1, 0, (NY,)), k_rec(1, 0, 1, X, (X,), (), [])]
        out, _, _ = results(parts, use_sat=False)
        self.assertEqual(out[0]["class_d"], "N")

    def test_csv_row(self):
        parts = [a_rec((NX, Y, Z)), b"Z", c_rec(1, 1, 0, (A_,)), k_rec(1, 0, 1, X, (X,), (), [(NY, NA), (NZ, NA)])]
        with tempfile.TemporaryDirectory() as d:
            path = trace(Path(d), parts, fields=[1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0, 16])
            summary, _ = NC.analyze(path)
            r = NC.row("t", summary)
            self.assertEqual((r["g_used"], r["g_used_D_L"], r["g_used_D0_L"], r["g_used_D_N"]), (1, 1, 1, 0))
            csv_path = Path(d) / "x.csv"
            NC.write_csv(str(csv_path), r)
            NC.write_csv(str(csv_path), {**r, "name": "u"})
            NC.write_csv(str(csv_path), r)  # the same name again: replaced
            lines = csv_path.read_text().strip().splitlines()
        self.assertEqual(len(lines), 3)


@unittest.skip("C21 (17 Nov): -acdc-fixed, -acdc-lookahead and -acdc-trace were removed; their code is at the tag acdc-fixed-last")
class SolverTraceTest(unittest.TestCase):
    """On traces of the real solver, every explanation reproduces its contradiction, every unused contradiction is
    refuted by propagation, and the classes agree with a complete procedure (z3 and the small DPLL of the tests)."""

    def test_random_instances(self):
        import fuzz

        tested = used = 0
        for i in range(20):
            rng = random.Random(7_000_003 + i)
            inst = fuzz.random_instance(rng, 20, True, True)
            with tempfile.TemporaryDirectory() as d:
                wcnf = Path(d) / "i.wcnf"
                wcnf.write_text(fuzz.instance_text(inst))
                tr = Path(d) / "i.trace.gz"
                subprocess.run([str(BINARY), "-acdc-fixed", "-acdc-lookahead", f"-acdc-trace={tr}", "-rnd-seed=1", str(wcnf)],
                               capture_output=True, text=True, timeout=60)
                if not tr.exists():
                    continue
                checked = []

                def on_group(info):
                    if len(checked) >= 120:
                        return
                    checked.append(1)
                    for f, formula in (("class_d", info["D"]), ("class_0", info["D0"])):
                        sat = dpll(formula, info["N"] + list(info["A"]))
                        c = info[f]
                        self.assertEqual(c == "L", sat, (i, f, c, info["call"]))
                        self.assertIn(c, "NPL")

                summary, problems = NC.analyze(tr, on_group=on_group)
                self.assertEqual(problems, [], f"instance {i}")
                c = summary["counts"]
                tested += summary["tested"]
                used += c[("g", 1, "n")] + c[("f", 1, "n")]
        self.assertGreater(tested, 0)
        self.assertGreater(used, 0, "no instance had a contradiction that used a constraint")


if __name__ == "__main__":
    unittest.main()
