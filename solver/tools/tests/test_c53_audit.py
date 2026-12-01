"""Regression cases for the unweighted encoder and C53 correctness fixes."""

import json
import subprocess
import sys
import unittest
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
BINARY = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"
sys.path.insert(0, str(SOLVER / "tools"))

import brute
import check
import wcnf


@unittest.skipUnless(BINARY.is_file(), "build the unweighted solver to run its C53 regression")
class PreprocessingAuditTest(unittest.TestCase):
    def test_feasible_optimum_can_violate_every_soft_clause(self):
        witness = SOLVER / "tests" / "data" / "c53_all_soft_violated.wcnf"
        inst = wcnf.read(str(witness))
        expected = brute.solve(inst, 3)
        self.assertEqual(expected["cost"], len(inst.soft))
        for flags in ([], ["-acdc-encode"], ["-acdc-encode", "-acdc-nonstrict"]):
            with self.subTest(flags=flags):
                run = subprocess.run([str(BINARY), "-no-acdc-low-degree", *flags, str(witness)],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 30, run.stderr)
                self.assertEqual(check.check_output(inst, run.stdout, expected), [])

    def test_encoder_reports_contradictory_hard_clauses(self):
        witness = SOLVER / "tests" / "data" / "c53_encoder_hard_unsat.wcnf"
        inst = wcnf.read(str(witness))
        expected = brute.solve(inst, 5)
        self.assertEqual(expected["status"], "UNSATISFIABLE")
        for flags in ([], ["-acdc-encode"], ["-acdc-encode", "-acdc-nonstrict"]):
            with self.subTest(flags=flags):
                run = subprocess.run([str(BINARY), "-no-acdc-low-degree", *flags, str(witness)],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 20, run.stderr)
                self.assertEqual(check.check_output(inst, run.stdout, expected), [])

    def test_prep_telemetry_and_prep_only(self):
        witness = SOLVER / "tests" / "data" / "c53_audit_max2sat.wcnf"
        inst = wcnf.read(str(witness))
        optimum = brute.solve(inst, 4)
        self.assertEqual(optimum["cost"], 2)
        flags = ["-no-acdc-low-degree", "-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay",
                 "-acdc-order-degree=-1", "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
        run = subprocess.run([str(BINARY), *flags, str(witness)], capture_output=True, text=True, timeout=10)
        self.assertEqual(run.returncode, 30, run.stderr)
        self.assertEqual(check.check_output(inst, run.stdout, optimum), [])
        prep = next(json.loads(s[len("c prep "):]) for s in run.stdout.splitlines() if s.startswith("c prep {"))
        self.assertIn("encoder", [step["step"] for step in prep["steps"]])

        prep_only = subprocess.run([str(BINARY), *flags, "-acdc-prep-only", str(witness)],
                                   capture_output=True, text=True, timeout=10)
        self.assertEqual(prep_only.returncode, 0, prep_only.stderr)
        self.assertIn("c acdc-prep-only: stopped when the search starts", prep_only.stdout)


if __name__ == "__main__":
    unittest.main()
