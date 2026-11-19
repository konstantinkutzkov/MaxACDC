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
        runs = {("maxcdcl", A, 1): run(trace="0.4:127 22.3:111"), ("maxacdc", A, 1): run()}
        todo, waiting = C.jobs(runs, instances=(A,), seeds=(1, 2))
        got = [(cfg, s, C.given(flags), limit) for cfg, p, s, flags, limit in todo]
        self.assertEqual(got, [("maxcdcl", 2, None, 3600), ("p1_maxacdc", 1, 111, 3480),
                               ("maxacdc_b2", 1, None, 3600), ("maxacdc_b2", 2, None, 3600),
                               ("maxacdc_b4", 1, None, 3600), ("maxacdc_b4", 2, None, 3600),
                               ("maxacdc", 2, None, 3600)])
        self.assertEqual(waiting, 1)  # the phase-2 run of seed 2
        self.assertNotIn("p1_maxcdcl", C.CONFIGS)  # no variant of MaxCDCL (19 Nov)
        flags = next(f for cfg, p, s, f, _ in todo if cfg == "p1_maxacdc")
        self.assertEqual(flags[:-1], C.CONFIGS["maxacdc"])
        # where budget 4 keeps budget 2's constraints, it is not run
        todo, _ = C.jobs(runs, instances=(A,), seeds=(1, 2), same={A: True})
        self.assertNotIn("maxacdc_b4", [j[0] for j in todo])

    def test_the_budgets(self):
        self.assertIn("-acdc-budget=1", C.CONFIGS["maxacdc"])
        self.assertEqual([f for f in C.CONFIGS["maxacdc_b2"] if "budget" in f], ["-acdc-budget=2"])
        self.assertEqual([f for f in C.CONFIGS["maxacdc_b4"] if "budget" in f], ["-acdc-budget=4"])
        self.assertEqual(len(C.CONFIGS["maxacdc_b4"]), len(C.CONFIGS["maxacdc"]))

    def test_no_phase_2_where_maxcdcl_finishes_within_phase_1(self):
        runs = {("maxcdcl", A, 1): run(user="100", trace="1.0:111"), ("maxacdc", A, 1): run()}
        todo, waiting = C.jobs(runs, instances=(A,), seeds=(1,))
        self.assertEqual(([j[0] for j in todo], waiting), (["maxacdc_b2", "maxacdc_b4"], 0))
        self.assertEqual(C.pair_time("p1_maxacdc", A, 1, runs), (True, 100.0))


class PairTimeTest(unittest.TestCase):
    def test_both_phases_counted_and_phase_2_within_3480_s(self):
        runs = {("maxcdcl", B, 1): run(user="2581", trace="108.2:52"),
                ("p1_maxacdc", B, 1): run(user="1284.4", init_ub="52")}
        self.assertEqual(C.pair_time("p1_maxacdc", B, 1, runs), (True, 1404.4))
        runs[("p1_maxacdc", B, 1)] = run(user="3500", init_ub="52")  # ok at 3,500 s: beyond phase 2's limit
        self.assertEqual(C.pair_time("p1_maxacdc", B, 1, runs), (False, 3600.0))
        self.assertEqual(C.pair_time("maxcdcl", B, 1, runs), (True, 2581.0))
        self.assertIsNone(C.pair_time("maxacdc", B, 1, runs))
        runs[("maxacdc_b2", B, 1)] = run(status="timeout", user="3600")
        self.assertEqual(C.pair_time("maxacdc_b4", B, 1, runs, same={B: True}), (False, 3600.0))
        self.assertIsNone(C.pair_time("maxacdc_b4", B, 1, runs, same={B: False}))


class EarlyTest(unittest.TestCase):
    def test_when_each_first_holds_the_cost_both_reach(self):
        # reg4-190_s3, seed 1: MaxCDCL holds 52 at 108 s, MaxACDC only at 3,100 s
        runs = {("maxcdcl", B, 1): dict(run(trace="0.3:62 23.8:54 108.2:52"), best="52"),
                ("maxacdc", B, 1): dict(run(trace="2.5:62 600.0:54 3100.0:52"), best="52"),
                ("maxcdcl", B, 2): dict(run(trace="2.6:58"), best="58"),  # reg4-190_s2: MaxACDC better
                ("maxacdc", B, 2): dict(run(trace="22.6:58 466.7:54"), best="54")}
        self.assertEqual(C.early(B, 1, runs), (52, 108.2, 3100.0))
        self.assertEqual(C.early(B, 2, runs), (58, 2.6, 22.6))
        groups, later, n = C.early_groups(runs, instances=(B,), seeds=(1, 2))
        self.assertEqual((later, n), (2, 2))
        self.assertAlmostEqual(groups[0][0], 3100.0 / 108.2)


class CompareTest(unittest.TestCase):
    def test_more_solved_wins_then_the_band_of_two_standard_errors(self):
        runs = {}
        for s, (x, y) in enumerate([(100, 200), (110, 200), (90, 200)], 1):
            runs[("maxacdc", A, s)] = run(user=str(x))
            runs[("maxcdcl", A, s)] = run(user=str(y), trace="1.0:111")
        na, nb, n, groups, verdict = C.compare("maxacdc", "maxcdcl", runs, instances=(A,), seeds=(1, 2, 3))
        self.assertEqual((na, nb, n), (3, 3, 3))
        self.assertEqual(verdict, "as many solved, MaxACDC, budget 1 faster")
        runs[("maxacdc", A, 3)] = run(status="timeout", user="3600")
        self.assertEqual(C.compare("maxacdc", "maxcdcl", runs, instances=(A,), seeds=(1, 2, 3))[4],
                         "MaxCDCL solves more")


if __name__ == "__main__":
    unittest.main()
