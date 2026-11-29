"""Regression cases for the unweighted encoder and the C53 preprocessing loop."""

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
        for flags in ([], ["-acdc-encode", "-acdc-encode-after"], ["-acdc-encode", "-acdc-preprocess"]):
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
        configurations = [[], ["-acdc-encode"], ["-acdc-encode", "-acdc-esc-ticks=1"],
                          ["-acdc-encode", "-acdc-encode-after"]]
        for placement in (0, 1, 2):
            configurations.append(["-acdc-encode", "-acdc-preprocess", f"-acdc-prep-clauses={placement}"])
        for flags in configurations:
            with self.subTest(flags=flags):
                run = subprocess.run([str(BINARY), "-no-acdc-low-degree", *flags, str(witness)],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 20, run.stderr)
                self.assertEqual(check.check_output(inst, run.stdout, expected), [])

    def test_audit_removes_the_residual_formula_and_preserves_cost(self):
        witness = SOLVER / "tests" / "data" / "c53_audit_max2sat.wcnf"
        inst = wcnf.read(str(witness))
        optimum = brute.solve(inst, 4)
        self.assertEqual(optimum["cost"], 2)
        # Keep the witness intact for the C53 passes being tested.
        flags = ["-no-acdc-low-degree", "-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay",
                 "-acdc-order-degree=-1", "-acdc-gate-hard-only", "-acdc-nonstrict",
                 "-acdc-nonstrict-budget=2", "-acdc-preprocess", "-acdc-prep-clauses=0"]
        for audit in (False, True):
            with self.subTest(audit=audit):
                run = subprocess.run([str(BINARY), *flags, *(["-acdc-prep-audit"] if audit else []), str(witness)],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 30, run.stderr)
                self.assertEqual(check.check_output(inst, run.stdout, optimum), [])
                lines = run.stdout.splitlines()
                audits = [json.loads(s[len("c prep-audit "):]) for s in lines if s.startswith("c prep-audit ")]
                if audit:
                    self.assertTrue(audits)
                    self.assertFalse(audits[-1]["changed"])
                    prep = next(json.loads(s[len("c prep "):]) for s in lines if s.startswith("c prep {"))
                    final = prep["steps"][-1]
                    self.assertEqual([final[k][1] for k in ("clauses", "lits", "soft")], [0, 0, 0])
                else:
                    self.assertEqual(audits, [])


if __name__ == "__main__":
    unittest.main()
