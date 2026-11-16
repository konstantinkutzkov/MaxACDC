"""Tests of the exactness harness, with a fake solver that can inject faults."""

from __future__ import annotations

import io
import random
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
FAKE = Path(__file__).with_name("fake_solver.py")
FAKE_EXTERNAL = Path(__file__).with_name("fake_external.py")
sys.path.insert(0, str(TOOLS))

import fuzz  # noqa: E402
from wcnf import parse, read  # noqa: E402


def run_fuzz(config: str, save_dir: str, count: int = 30, extra: tuple[str, ...] = ()) -> tuple[int, str]:
    argv = ["--solver", f"{sys.executable} {FAKE}", f"--config={config}", "--count", str(count),
            "--seed", "3", "--max-vars", "8", "--save-dir", save_dir, "--max-shrinks", "1",
            "--shrink-budget", "150"] + list(extra)
    out = io.StringIO()
    with redirect_stdout(out):
        code = fuzz.main(argv)
    return code, out.getvalue()


class FuzzTest(unittest.TestCase):
    def test_correct_solver_passes(self):
        with tempfile.TemporaryDirectory() as save:
            code, out = run_fuzz("", save)
            self.assertEqual(code, 0, out)
            self.assertEqual(list(Path(save).iterdir()), [])

    def test_wrong_optimum_is_found_shrunk_and_replayed(self):
        with tempfile.TemporaryDirectory() as save:
            code, out = run_fuzz("--bug=drop4", save, count=60)
            self.assertEqual(code, 1, out)
            saved = sorted(Path(save).glob("wrong-*.wcnf"))
            self.assertEqual(len(saved), 1, out)
            inst = read(str(saved[0]))
            clauses = list(inst.hard) + [lits for _, lits in inst.soft]
            self.assertLessEqual(len(clauses), 4, saved[0].read_text())
            self.assertTrue(any(len(lits) == 4 for lits in clauses))
            # The saved regression is replayed: it fails again with the bug
            # and passes with the correct solver.
            code, out = run_fuzz("--bug=drop4", save, count=0)
            self.assertEqual(code, 1, out)
            self.assertIn("FAIL regression", out)
            code, out = run_fuzz("", save, count=0)
            self.assertEqual(code, 0, out)

    def test_known_failure_must_still_fail(self):
        # C21: a listed known failure that still fails passes the run; one that passes is reported and counted
        four = "p wcnf 4 5 100\n10 1 2 3 4 0\n1 -1 0\n1 -2 0\n1 -3 0\n1 -4 0\n"
        with tempfile.TemporaryDirectory() as save:
            (Path(save) / "four.wcnf").write_text(four)
            (Path(save) / "known_failures.txt").write_text("# test\nfour.wcnf | --bug=drop4 | the fake drops a clause\n")
            code, out = run_fuzz("", save, count=0)
            self.assertEqual(code, 0, out)
            self.assertIn("still wrong, as expected", out)
            # the replay of the regressions leaves the listed pair out, so the run passes under that configuration
            code, out = run_fuzz("--bug=drop4", save, count=0)
            self.assertEqual(code, 0, out)
            self.assertNotIn("FAIL regression", out)
            (Path(save) / "known_failures.txt").write_text("four.wcnf |  | fixed by now\n")
            code, out = run_fuzz("", save, count=0)
            self.assertEqual(code, 1, out)
            self.assertIn("UNEXPECTED PASS", out)

    def test_unsolved_and_crash_kinds(self):
        with tempfile.TemporaryDirectory() as save:
            code, out = run_fuzz("--bug=unknown", save, count=5)
            self.assertEqual(code, 1)
            self.assertTrue(list(Path(save).glob("unsolved-*.wcnf")), out)
        with tempfile.TemporaryDirectory() as save:
            code, out = run_fuzz("--bug=crash", save, count=60)
            self.assertEqual(code, 1, out)
            self.assertTrue(list(Path(save).glob("exit-*.wcnf")), out)

    def test_instances_are_reproducible(self):
        a = fuzz.instance_text(fuzz.random_instance(random.Random(42), 20))
        b = fuzz.instance_text(fuzz.random_instance(random.Random(42), 20))
        self.assertEqual(a, b)
        self.assertLessEqual(parse(a).num_vars, 20)

    def test_unweighted_instances_have_unit_weights(self):
        for seed in range(50):
            inst = fuzz.random_instance(random.Random(seed), 12, unweighted=True)
            self.assertTrue(all(w == 1 for w, _ in inst.soft), seed)

    def test_max2sat_instances_have_no_hard_or_long_clauses(self):
        for seed in range(50):
            inst = fuzz.random_instance(random.Random(seed), 12, unweighted=True, max2sat=True)
            self.assertEqual(inst.hard, [], seed)
            self.assertTrue(all(w == 1 for w, _ in inst.soft), seed)
            for _, lits in inst.soft:
                clause = set(lits)
                if not any(-lit in clause for lit in clause):  # tautologies drop out
                    self.assertLessEqual(len(clause), 2, (seed, lits))

    def test_evaluation_exit_codes_are_accepted_only_when_given(self):
        external = f"{sys.executable} {FAKE_EXTERNAL}"
        with tempfile.TemporaryDirectory() as save:
            code, out = run_fuzz("", save, count=20, extra=("--solver", external, "--unweighted",
                                                             "--exit-codes", "20,30", "--no-save"))
            self.assertEqual(code, 0, out)
            code, out = run_fuzz("", save, count=5, extra=("--solver", external, "--unweighted", "--no-save"))
            self.assertEqual(code, 1, out)
            self.assertIn("exit code 30", out)

    def test_shrink_keeps_the_failure(self):
        text = "1 1 0\n2 -1 2 0\nh 3 4 5 6 0\n4 2 0\n"
        small = fuzz.shrink(text, lambda t: any(len(lits) == 4 for lits in parse(t).hard), budget=200)
        inst = parse(small)
        self.assertEqual(inst.soft, [])
        self.assertEqual(inst.hard, [(1, 2, 3, 4)])


if __name__ == "__main__":
    unittest.main()
