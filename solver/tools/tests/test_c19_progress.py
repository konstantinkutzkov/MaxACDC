"""Tests of the progress set's seeds and error bars (tools/analysis/c19_progress.py, C20)."""

import json
import math
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c19_progress as P  # noqa: E402


def run(status, instructions=100, conflicts=10, best="", lb=""):
    return dict(status=status, instructions=str(instructions), conflicts=str(conflicts), best=str(best), lb=str(lb))


class SeedsTest(unittest.TestCase):
    def test_parse_seeds(self):
        self.assertEqual(P.parse_seeds("1-10"), list(range(1, 11)))
        self.assertEqual(P.parse_seeds("3,1,2"), [1, 2, 3])
        self.assertEqual(P.parse_seeds("1-3,7"), [1, 2, 3, 7])
        with self.assertRaises(Exception):
            P.parse_seeds("0-3")

    def test_fmt_seeds(self):
        self.assertEqual(P.fmt_seeds(list(range(1, 11))), "1-10")
        self.assertEqual(P.fmt_seeds([1, 3]), "1,3")
        self.assertEqual(P.fmt_seeds([4]), "4")

    def test_label_seeds_from_manifest_else_old_seeds(self):
        old = P.RES
        with tempfile.TemporaryDirectory() as d:
            P.RES = Path(d)
            try:
                raw = Path(d) / "raw" / "c19_progress_new"
                raw.mkdir(parents=True)
                (raw / "manifest.json").write_text(json.dumps({"seeds": list(range(1, 11))}))
                self.assertEqual(P.label_seeds("new"), list(range(1, 11)))
                self.assertEqual(P.label_seeds("before_manifests"), [1, 2, 3])
            finally:
                P.RES = old


class SpreadTest(unittest.TestCase):
    def test_mean_and_standard_error(self):
        # Two instances, log ratios (0, 0.2) and (-0.1, 0.1): mean 0.05; variances 0.02 and 0.02;
        # standard error sqrt(2 * 0.02 + 2 * 0.02) / 4 = sqrt(0.08) / 4.
        m, se = P.spread([[1.0, math.exp(0.2)], [math.exp(-0.1), math.exp(0.1)]])
        self.assertAlmostEqual(m, math.exp(0.05))
        self.assertAlmostEqual(se, math.sqrt(0.08) / 4)

    def test_single_ratio_takes_the_pooled_variance(self):
        m, se = P.spread([[1.0, math.exp(0.2)], [math.exp(0.3)]])
        self.assertAlmostEqual(m, math.exp(0.5 / 3))
        self.assertAlmostEqual(se, math.sqrt(2 * 0.02 + 1 * 0.02) / 3)

    def test_show_spread(self):
        self.assertEqual(P.show_spread([[]]), "-")
        self.assertEqual(P.show_spread([[0.9]]), "0.90")
        self.assertEqual(P.show_spread([[1.0, 1.0]]), "1.00 (1.00-1.00)")


class PairsTest(unittest.TestCase):
    def test_ratios_only_where_both_solve(self):
        ours = [run("ok", 90, 9), run("timeout"), run("ok", 50, 5), None]
        theirs = [run("ok", 100, 10), run("ok"), run("timeout"), run("ok")]
        self.assertEqual(P.pair_ratios(ours, theirs), ([0.9], [0.9]))

    def test_neither_solves(self):
        ours = [run("timeout", best=136, lb=128), run("timeout", best=137, lb=129), run("ok")]
        theirs = [run("timeout", best=136, lb=127), run("timeout", best="", lb=128), run("timeout")]
        self.assertEqual(P.neither(ours, theirs), "2 seeds: best 137 / 136 (136 / 136); bound 129 / 128 (129 / 128)")
        self.assertEqual(P.neither([run("ok")], [run("ok")]), "-")


if __name__ == "__main__":
    unittest.main()
