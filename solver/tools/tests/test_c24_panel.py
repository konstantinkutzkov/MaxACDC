"""Tests of the rule that picks the hard panel's candidates (tools/analysis/c24_panel.py, C24)."""

import sys
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c24_panel as C  # noqa: E402

MSE = "data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/{}/{}.wcnf"


def row(family, path, status="timeout", best="", lb=""):
    return dict(family=family, instance=path, status=status, best=best, lb=lb, user="180", seed="1")


class GroupTest(unittest.TestCase):
    def test_groups(self):
        self.assertEqual(C.group(row("maxcut", MSE.format("random", "x"))), "maxcut/random")
        self.assertEqual(C.group(row("gen-gnp-d16", "data/generated/c19/gen-gnp-d16-120/gen-gnp-d16-120_s1.wcnf")),
                         "gen-gnp-d16-120")
        self.assertEqual(C.group(row("biqmac-g05", "data/converted/data/biqmac/all/mac/rudy/g05_60.3.wcnf")),
                         "biqmac-g05")


class CandidatesTest(unittest.TestCase):
    def test_smallest_gaps_per_group_and_the_leads(self):
        rows = [row("maxcut", MSE.format("random", "a"), best="100", lb="50"),
                row("maxcut", MSE.format("random", "b"), best="100", lb="90"),
                row("maxcut", MSE.format("random", "c"), best="100", lb="80"),
                row("maxcut", MSE.format("random", "d"), status="ok", best="90"),  # solved: not a candidate
                row("maxcut", MSE.format("random", "e")),  # no solution: not a candidate
                row("maxcut", MSE.format("HanLin", "spinglass5_1.pm3")),  # a lead, whatever its state
                row("ramsey", "data/mse/ramsey/r.wcnf")]
        got = [(g, Path(p).name, why.split(",")[0]) for g, p, why, _ in C.candidates(2, rows, {})]
        self.assertEqual(got, [("maxcut/HanLin", "spinglass5_1.pm3.wcnf", "a lead of the C20 report"),
                               ("maxcut/random", "b.wcnf", "not solved in 180 s"),
                               ("maxcut/random", "c.wcnf", "not solved in 180 s")])


class RunListTest(unittest.TestCase):
    def test_leads_first_then_the_extra_seeds_in_the_window_none_twice_or_done(self):
        cands = [("g", "a.wcnf", "hour run: solved in 400 s", None), ("g", "b.wcnf", "not solved in 180 s, gap 9%", None),
                 ("g", "spinglass5_1.pm3.wcnf", "a lead of the C20 report", None)]
        hour = {"a.wcnf": dict(status="ok", user="400"), "x.wcnf": dict(status="ok", user="200"),
                "y.wcnf": dict(status="timeout", user="3600")}
        got = C.run_list(cands, hour, [2, 3], done={("a.wcnf", 3)})
        self.assertEqual(got, [("spinglass5_1.pm3.wcnf", 1), ("b.wcnf", 1), ("a.wcnf", 2)])


if __name__ == "__main__":
    unittest.main()
