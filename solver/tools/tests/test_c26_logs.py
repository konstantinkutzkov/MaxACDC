"""Tests of the split of a run's conflicts by its bound lines (tools/analysis/c26_logs.py, C26)."""

import sys
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c26_logs as L  # noqa: E402

SOLVED = """c UB=1 fails, cnfls=0, hcnfls=0
c UB=2 fails, cnfls=7, hcnfls=2
c UB=32 fails, cnfls=2683, hcnfls=33
c UB=64 succs, confls=3588, hconfls=63,  62 soft cls unsat
c UB=62 succs, confls=3835, hconfls=80,  60 soft cls unsat
c UB=54 succs, confls=226955, hconfls=15613,  52 soft cls unsat
c UB=52 fails, cnfls=2232193, hcnfls=180764
s OPTIMUM FOUND
c conflicts             : 2232193 (865.00 /sec)
"""


class SplitTest(unittest.TestCase):
    def test_caps_reach_below(self):
        self.assertEqual(L.split(SOLVED), (2683, 226955 - 2683, 2232193 - 226955))

    def test_a_first_cap_that_succeeds_at_the_end(self):  # threshold128_9: the cap 1 succeeds, nothing below
        text = "c UB=1 succs, confls=219794, hconfls=0\ns OPTIMUM FOUND\nc conflicts             : 219794\n"
        self.assertEqual(L.split(text), (0, 219794, 0))

    def test_a_proof_with_no_conflicts_after_the_last_solution(self):
        text = SOLVED.replace("2232193", "226955")
        self.assertEqual(L.split(text), (2683, 226955 - 2683, 0))

    def test_unsolved_or_without_a_solution(self):
        self.assertIsNone(L.split(SOLVED.replace("s OPTIMUM FOUND", "c *** INTERRUPTED ***")))
        self.assertIsNone(L.split("c UB=1 fails, cnfls=0\ns OPTIMUM FOUND\nc conflicts : 5\n"))


if __name__ == "__main__":
    unittest.main()
