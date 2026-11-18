"""Tests of the two-phase runs on C24's four instances (tools/analysis/c26_phases.py, C26 step 3)."""

import sys
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c26_phases as C  # noqa: E402

A, B = "data/generated/c19/gen-gnp-d16-120/gen-gnp-d16-120_s1.wcnf", "x/gen-maxcut-reg4-190/r.mc.wcnf"


def run(status="ok", user="300", real=None, trace="", init_ub=""):
    return dict(status=status, user=user, real=real or user, o_trace=trace, init_ub=init_ub, best="")


class Phase1Test(unittest.TestCase):
    def test_the_cost_held_at_120_s(self):
        self.assertEqual(C.phase1(run(trace="0.4:127 22.3:111 300.0:110")), (111, False))
        self.assertEqual(C.phase1(run(trace="130.0:111")), (None, False))  # no solution by 120 s

    def test_unsure_when_the_cpu_clock_could_put_the_next_solution_before_120_s(self):
        # the wall clock says 121 s, but the run had 0.98 of the wall clock as CPU time: 118.6 s of CPU
        self.assertEqual(C.phase1(run(user="980", real="1000", trace="5.0:50 121.0:48")), (50, True))
        self.assertEqual(C.phase1(run(user="999", real="1000", trace="5.0:50 158.0:48")), (50, False))

    def test_given_and_family(self):
        self.assertEqual(C.given(["-acdc-encode", "-init-ub=52"]), 52)
        self.assertIsNone(C.given(["-acdc-encode"]))
        self.assertEqual(C.family(A), "gen-gnp-d16")


class JobsTest(unittest.TestCase):
    def test_maxcdcl_first_then_phase_2_with_phase_1s_cost_and_the_rest_waiting(self):
        runs = {("maxcdcl", A, 1): run(trace="0.4:127 22.3:111"), ("maxacdc", A, 1): run(),
                ("p1_maxcdcl", A, 1): run(init_ub="111")}
        todo, waiting = C.jobs(runs, instances=(A,), seeds=(1, 2))
        got = [(cfg, s, C.given(flags), limit) for cfg, p, s, flags, limit in todo]
        self.assertEqual(got, [("maxcdcl", 2, None, 3600), ("p1_maxacdc", 1, 111, 3480), ("maxacdc", 2, None, 3600)])
        self.assertEqual(waiting, 2)  # both phase-2 runs of seed 2
        flags = next(f for cfg, p, s, f, _ in todo if cfg == "p1_maxacdc")
        self.assertEqual(flags[:-1], C.CONFIGS["maxacdc"])

    def test_no_phase_2_where_maxcdcl_finishes_within_phase_1(self):
        runs = {("maxcdcl", A, 1): run(user="100", trace="1.0:111"), ("maxacdc", A, 1): run()}
        self.assertEqual(C.jobs(runs, instances=(A,), seeds=(1,)), ([], 0))
        self.assertEqual(C.pair_time("p1_maxacdc", A, 1, runs), (True, 100.0))


class PairTimeTest(unittest.TestCase):
    def test_both_phases_counted_and_phase_2_within_3480_s(self):
        runs = {("maxcdcl", B, 1): run(user="2581", trace="108.2:52"),
                ("p1_maxacdc", B, 1): run(user="1284.4", init_ub="52"),
                ("p1_maxcdcl", B, 1): run(user="3500", init_ub="52")}  # ok at 3,500 s: beyond phase 2's limit
        self.assertEqual(C.pair_time("p1_maxacdc", B, 1, runs), (True, 1404.4))
        self.assertEqual(C.pair_time("p1_maxcdcl", B, 1, runs), (False, 3600.0))
        self.assertEqual(C.pair_time("maxcdcl", B, 1, runs), (True, 2581.0))
        self.assertIsNone(C.pair_time("maxacdc", B, 1, runs))


class CompareTest(unittest.TestCase):
    def test_more_solved_wins_then_the_band_of_two_standard_errors(self):
        runs = {}
        for s, (x, y) in enumerate([(100, 200), (110, 200), (90, 200)], 1):
            runs[("maxacdc", A, s)] = run(user=str(x))
            runs[("maxcdcl", A, s)] = run(user=str(y), trace="1.0:111")
        na, nb, n, groups, verdict = C.compare("maxacdc", "maxcdcl", runs, instances=(A,), seeds=(1, 2, 3))
        self.assertEqual((na, nb, n), (3, 3, 3))
        self.assertEqual(verdict, "as many solved, MaxACDC faster")
        runs[("maxacdc", A, 3)] = run(status="timeout", user="3600")
        self.assertEqual(C.compare("maxacdc", "maxcdcl", runs, instances=(A,), seeds=(1, 2, 3))[4],
                         "MaxCDCL solves more")


if __name__ == "__main__":
    unittest.main()
