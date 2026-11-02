"""Tests of the Python tools: reader, generators, brute force and checker.

Run from solver/:  python3 -m unittest discover -s tools/tests
"""

from __future__ import annotations

import io
import itertools
import random
import sys
import unittest
from collections import Counter
from contextlib import redirect_stdout
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
DATA = TOOLS.parent / "tests" / "data"
sys.path.insert(0, str(TOOLS))

import brute  # noqa: E402
import check  # noqa: E402
import gen  # noqa: E402
from wcnf import FormatError, evaluate, parse, read  # noqa: E402


def generate(args: list[str]) -> str:
    out = io.StringIO()
    with redirect_stdout(out):
        gen.main(args)
    return out.getvalue()


def naive(inst):
    """The optimum by evaluating every assignment one by one."""
    best, count, feasible = None, 0, False
    for bits in itertools.product((0, 1), repeat=inst.num_vars):
        hard_ok, score, _ = evaluate(inst, list(bits))
        if not hard_ok:
            continue
        feasible = True
        if best is None or score > best:
            best, count = score, 1
        elif score == best:
            count += 1
    return feasible, best, count


class ReaderTest(unittest.TestCase):
    def test_old_and_new_wcnf_agree(self):
        a, b = read(str(DATA / "example.wcnf")), read(str(DATA / "example_old.wcnf"))
        self.assertEqual((a.num_vars, a.hard, a.soft), (b.num_vars, b.hard, b.soft))
        self.assertEqual(a.hard, [(1, 2)])
        self.assertEqual(a.soft, [(3, (-1,)), (2, (-2, 3)), (1, (-3, 4))])

    def test_cnf_and_headerless_cnf(self):
        self.assertEqual(parse("p cnf 2 2\n1 -2 0\n2 0\n").soft, [(1, (1, -2)), (1, (2,))])
        self.assertEqual(read(str(DATA / "headerless.cnf")).soft, [(1, (1, -2)), (1, (2,))])

    def test_multiline_clause_and_end_marker(self):
        inst = parse("p cnf 3 2\n1 -2\n3 0\n%\n0\n")
        self.assertEqual(inst.soft, [(1, (1, -2, 3))])

    def test_maxcut_encoding(self):
        inst = read(str(DATA / "triangle.mc"), "maxcut")
        self.assertEqual(inst.cut_offset, 9)
        edges = [(1, 2, 1), (2, 3, -2), (1, 3, 4)]
        for bits in itertools.product((0, 1), repeat=3):
            cut = sum(w for i, j, w in edges if bits[i - 1] != bits[j - 1])
            self.assertEqual(evaluate(inst, list(bits))[1] - inst.cut_offset, cut)

    def test_rejects_malformed_input(self):
        for text in ("h 1 2\n", "-3 1 0\n", "1 x 0\n", "p wcnf 2 1 5\nh 1 0\n", "1 1 0\np cnf 1 1\n"):
            with self.assertRaises(FormatError, msg=text):
                parse(text)
        with self.assertRaises(FormatError):
            parse("2 2\n1 2 1\n", "maxcut")
        with self.assertRaises(FormatError):
            parse("2 1\n1 2 2.5\n", "maxcut")


class BruteTest(unittest.TestCase):
    def test_hand_computed_cases(self):
        cases = [
            ("1 1 0\n1 -1 0\n", dict(score=1, cost=1, num_optima=2)),
            ("1 1 2 0\n1 -1 0\n1 -2 0\n", dict(score=2, cost=1, num_optima=3)),
            ("h 1 0\n5 -1 0\n1 2 0\n", dict(score=1, cost=5, num_optima=1, assignment=[1, 1])),
            ("3 0\n1 1 0\n", dict(score=1, cost=3, num_optima=1)),
            ("1 1 -1 0\n", dict(score=1, cost=0, num_optima=2)),
            ("", dict(score=0, cost=0, num_optima=1, assignment=[])),
        ]
        for text, expected in cases:
            result = brute.solve(parse(text))
            self.assertEqual(result["status"], "OPTIMUM", text)
            for key, value in expected.items():
                self.assertEqual(result[key], value, f"{text!r}: {key}")

    def test_unsatisfiable_hard_clauses(self):
        self.assertEqual(brute.solve(parse("h 1 0\nh -1 0\n1 2 0\n"))["status"], "UNSATISFIABLE")
        self.assertEqual(brute.solve(parse("h 0\n1 1 0\n"))["status"], "UNSATISFIABLE")

    def test_example_files(self):
        result = brute.solve(read(str(DATA / "example.wcnf")))
        self.assertEqual((result["score"], result["cost"]), (6, 0))
        self.assertEqual(result["assignment"], [0, 1, 1, 1])
        result = brute.solve(read(str(DATA / "triangle.mc"), "maxcut"))
        self.assertEqual((result["score"], result["cut"]), (14, 5))

    def test_matches_naive_enumeration(self):
        rng = random.Random(7)
        for _ in range(150):
            n = rng.randint(0, 7)
            inst = gen.gen_maxsat(rng, max(n, 1), rng.randint(0, 14), [0, 1, 2, 3, 4],
                                  rng.choice((1, 1, 5, 1000)), rng.choice((0.0, 0.3)), rng.random() < 0.5)
            feasible, best, count = naive(inst)
            result = brute.solve(inst)
            if not feasible:
                self.assertEqual(result["status"], "UNSATISFIABLE")
                continue
            self.assertEqual((result["score"], result["num_optima"]), (best, count))
            hard_ok, score, cost = evaluate(inst, result["assignment"])
            self.assertTrue(hard_ok)
            self.assertEqual((score, cost), (result["score"], result["cost"]))

    def test_twenty_variables(self):
        rng = random.Random(3)
        inst = gen.gen_maxsat(rng, 20, 90, [2, 3], 3, 0.1, True)
        result = brute.solve(inst)
        self.assertEqual(result["status"], "OPTIMUM")
        self.assertEqual(evaluate(inst, result["assignment"])[1], result["score"])


class GeneratorTest(unittest.TestCase):
    COMMANDS = [
        ["maxsat", "--vars", "12", "--clauses", "40", "--lengths", "1,2,3", "--max-weight", "9",
         "--hard", "0.25", "--planted"],
        ["paper", "--vars", "10", "--model", "biased"],
        ["paper", "--vars", "10", "--model", "random_support"],
        ["gnp", "--vars", "30", "--degree", "5"],
        ["maxcut", "--vertices", "20", "--graph", "gnp", "--degree", "4", "--weights", "gauss"],
        ["maxcut", "--vertices", "20", "--graph", "regular", "--degree", "3", "--weights", "pm1"],
        ["maxcut", "--vertices", "20", "--graph", "sbm", "--blocks", "3"],
    ]

    def test_deterministic_for_a_seed(self):
        def body(text):  # without the comment line, which names the seed
            return [line for line in text.splitlines() if not line.startswith("c ")]

        for command in self.COMMANDS:
            first = generate(command + ["--seed", "1"])
            self.assertEqual(first, generate(command + ["--seed", "1"]), command)
            self.assertNotEqual(body(first), body(generate(command + ["--seed", "2"])), command)

    def test_outputs_parse(self):
        for command in self.COMMANDS:
            fmt = "maxcut" if command[0] == "maxcut" else "wcnf"
            inst = parse(generate(command + ["--seed", "5"]), fmt)
            self.assertGreater(len(inst.soft), 0, command)

    def test_maxsat_shape(self):
        inst = parse(generate(self.COMMANDS[0] + ["--seed", "4"]))
        self.assertEqual(inst.num_vars, 12)
        self.assertEqual(len(inst.hard) + len(inst.soft), 40)
        for lits in inst.hard + [c for _, c in inst.soft]:
            self.assertIn(len(lits), (1, 2, 3))
            self.assertEqual(len({abs(l) for l in lits}), len(lits))
        self.assertTrue(all(1 <= w <= 9 for w, _ in inst.soft))
        self.assertEqual(brute.solve(inst)["status"], "OPTIMUM")  # planted: satisfiable

    def test_planted_hard_clauses_are_satisfiable(self):
        for seed in range(20):
            inst = parse(generate(["maxsat", "--vars", "10", "--clauses", "60", "--lengths", "2,3",
                                   "--hard", "0.8", "--planted", "--seed", str(seed)]))
            self.assertEqual(brute.solve(inst)["status"], "OPTIMUM", seed)

    def test_regular_graph(self):
        for n, d in ((20, 3), (16, 6), (40, 9)):
            edges = gen.graph_regular(random.Random(n * d), n, d)
            self.assertEqual(len(edges), len(set(edges)))
            self.assertTrue(all(i < j for i, j in edges))
            self.assertEqual(Counter(v for e in edges for v in e), Counter({v: d for v in range(n)}))

    def test_paper_model_clauses(self):
        inst = parse(generate(["paper", "--vars", "8", "--model", "unbiased", "--seed", "3"]))
        self.assertEqual(inst.num_vars, 8)
        self.assertTrue(all(w == 1 and len(c) in (1, 2) for w, c in inst.soft))


class CheckTest(unittest.TestCase):
    def setUp(self):
        self.inst = read(str(DATA / "example.wcnf"))
        self.optimum = brute.solve(self.inst)

    def errors(self, output, with_optimum=True):
        return check.check_output(self.inst, output, self.optimum if with_optimum else None)

    def test_accepts_correct_output(self):
        self.assertEqual(self.errors("o 0\ns OPTIMUM FOUND\nv -1 2 3 4\nc score 6\n"), [])
        self.assertEqual(self.errors("o 0\ns OPTIMUM FOUND\nv 0111\n"), [])
        self.assertEqual(self.errors("o 3\ns UNKNOWN\nv 1 2 3 4\n"), [])
        self.assertEqual(self.errors("s UNKNOWN\n"), [])

    def test_rejects_wrong_output(self):
        wrong = [
            "o 1\ns OPTIMUM FOUND\nv -1 2 3 4\n",          # o line does not match
            "o 0\ns OPTIMUM FOUND\nv -1 2 3\n",            # a variable without a value
            "o 0\ns OPTIMUM FOUND\nv -1 2 3 4 -4\n",       # both values
            "o 2\ns UNKNOWN\nv -1 -2 3 4\n",               # violates the hard clause
            "o 3\ns OPTIMUM FOUND\nv 1 2 3 4\n",           # not optimal
            "s UNSATISFIABLE\n",                           # the hard clauses are satisfiable
            "s OPTIMUM FOUND\n",                           # optimum without a solution
            "o 0\ns OPTIMUM FOUND\ns UNKNOWN\nv -1 2 3 4\n",  # two s lines
            "o 0\ns OPTIMUM FOUND\nv -1 2 3 4\nc score 5\n",  # wrong score
        ]
        for output in wrong:
            self.assertNotEqual(self.errors(output), [], output)

    def test_unsatisfiable_instance(self):
        inst = parse("h 1 0\nh -1 0\n")
        optimum = brute.solve(inst)
        self.assertEqual(check.check_output(inst, "s UNSATISFIABLE\n", optimum), [])
        self.assertNotEqual(check.check_output(inst, "o 0\ns OPTIMUM FOUND\nv 1\n", optimum), [])


if __name__ == "__main__":
    unittest.main()
